// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, DirBuilder, File};
use std::io::{self, BufRead, BufReader, Read, Seek, SeekFrom, Write};
use std::os::unix::fs::DirBuilderExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const PAGE: u64 = 4096;
const GZIP_HEADER: &[u8] = b"\x1f\x8b\x08\0\0\0\0\0\x02\x03";

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, message)
}

fn little_endian<const N: usize>(source: &mut File, offset: u64) -> io::Result<[u8; N]> {
    source.seek(SeekFrom::Start(offset))?;
    let mut field = [0; N];
    source.read_exact(&mut field)?;
    Ok(field)
}

struct Boot {
    size: u64,
    kernel: u64,
    external_ramdisk: u64,
    signature: u64,
}

impl Boot {
    fn read(image: &mut File) -> io::Result<Self> {
        let metadata = image.metadata()?;
        if !metadata.is_file() || metadata.len() < PAGE + 64 {
            return Err(invalid("Truncated boot image"));
        }
        if &little_endian::<8>(image, 0)? != b"ANDROID!" {
            return Err(invalid("Missing Android boot magic"));
        }
        if u32::from_le_bytes(little_endian(image, 40)?) != 4
            || u32::from_le_bytes(little_endian(image, 20)?) != 1584
        {
            return Err(invalid("Expected an Android boot v4 header"));
        }
        let kernel = u64::from(u32::from_le_bytes(little_endian(image, 8)?));
        let external_ramdisk = u64::from(u32::from_le_bytes(little_endian(image, 12)?));
        let signature = u64::from(u32::from_le_bytes(little_endian(image, 1580)?));
        let minimum = PAGE
            + kernel.div_ceil(PAGE) * PAGE
            + external_ramdisk.div_ceil(PAGE) * PAGE
            + signature;
        if kernel < 64 || minimum > metadata.len() {
            return Err(invalid("Boot sections exceed the file"));
        }
        if &little_endian::<4>(image, PAGE + 56)? != b"ARM\x64" {
            return Err(invalid("Expected an uncompressed arm64 Image"));
        }
        Ok(Self {
            size: metadata.len(),
            kernel,
            external_ramdisk,
            signature,
        })
    }
}

fn locate_from_map(image: &mut File, boot: &Boot, map: &Path) -> io::Result<(u64, u64)> {
    let mut addresses = [None; 3];
    for line in BufReader::new(File::open(map)?).lines() {
        let line = line?;
        let mut fields = line.split_ascii_whitespace();
        let Some(address) = fields.next() else {
            continue;
        };
        let index = match fields.nth(1) {
            Some("_text") => 0,
            Some("__initramfs_start") => 1,
            Some("__initramfs_size") => 2,
            _ => continue,
        };
        if address.len() != 16
            || !address.bytes().all(|byte| byte.is_ascii_hexdigit())
            || addresses[index].is_some()
        {
            return Err(invalid("Invalid or duplicate System.map symbol"));
        }
        addresses[index] = u64::from_str_radix(address, 16).ok();
    }
    let [Some(text), Some(start), Some(size)] = addresses else {
        return Err(invalid("Missing required System.map symbol"));
    };
    let start = start
        .checked_sub(text)
        .ok_or_else(|| invalid("Invalid initramfs address"))?;
    let size_at = size
        .checked_sub(text)
        .ok_or_else(|| invalid("Invalid initramfs size address"))?;
    if start < 64 || start >= size_at || size_at > boot.kernel - 8 {
        return Err(invalid(
            "Initramfs symbols fall outside the expected Image layout",
        ));
    }
    let size = u64::from_le_bytes(little_endian(image, PAGE + size_at)?);
    if size == 0 || size > size_at - start {
        return Err(invalid("Embedded initramfs length exceeds the Image"));
    }
    Ok((PAGE + start, size))
}

fn hash_range(image: &mut File, offset: u64, length: u64) -> io::Result<String> {
    image.seek(SeekFrom::Start(offset))?;
    let mut child = Command::new("sha256sum")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    let mut input = child.stdin.take().expect("sha256sum input is piped");
    let copied = io::copy(&mut image.take(length), &mut input);
    drop(input);
    let output = child.wait_with_output()?;
    if copied? != length || !output.status.success() {
        return Err(invalid("Could not hash the complete image section"));
    }
    let digest = output
        .stdout
        .get(..64)
        .ok_or_else(|| invalid("Invalid SHA-256 output"))?;
    if !digest.iter().all(u8::is_ascii_hexdigit) {
        return Err(invalid("Invalid SHA-256 output"));
    }
    Ok(String::from_utf8_lossy(digest).into_owned())
}

fn read_json(path: &Path, flags: &str, expression: &str) -> io::Result<Vec<u8>> {
    let output = Command::new("jq")
        .arg(flags)
        .arg(expression)
        .arg("--")
        .arg(path)
        .output()?;
    if !output.status.success() {
        return Err(invalid("Invalid initramfs receipt"));
    }
    Ok(output.stdout)
}

fn find_headers(image: &mut File) -> io::Result<Vec<u64>> {
    image.seek(SeekFrom::Start(0))?;
    let mut buffer = [0; 65_536];
    let overlap_size = GZIP_HEADER.len() - 1;
    let mut overlap = 0;
    let mut cursor = 0;
    let mut offsets = Vec::new();
    loop {
        let count = image.read(&mut buffer[overlap..])?;
        if count == 0 {
            break;
        }
        let end = overlap + count;
        for (index, bytes) in buffer[..end].windows(GZIP_HEADER.len()).enumerate() {
            if bytes == GZIP_HEADER {
                if offsets.len() == 64 {
                    return Err(invalid("Unexpected candidate count for embedded gzip"));
                }
                offsets.push(cursor + index as u64 - overlap as u64);
            }
        }
        overlap = end.min(overlap_size);
        buffer.copy_within(end - overlap..end, 0);
        cursor += count as u64;
    }
    if offsets.is_empty() {
        return Err(invalid("Unexpected candidate count for embedded gzip"));
    }
    Ok(offsets)
}

fn locate_from_receipt(image: &mut File, boot: &Boot, receipt: &Path) -> io::Result<(u64, u64)> {
    let digest = read_json(
        receipt,
        "-er",
        ".boot.initramfs_sha256 | select(test(\"^[a-f0-9]{64}$\"))",
    )?;
    let size = read_json(
        receipt,
        "-er",
        ".boot.initramfs_bytes | select(. > 0 and . <= 67108864 and . == floor)",
    )?;
    let size = std::str::from_utf8(&size)
        .ok()
        .and_then(|s| s.trim_end().parse::<u64>().ok())
        .ok_or_else(|| invalid("Invalid initramfs receipt length"))?;
    let mut found = None;
    for offset in find_headers(image)? {
        if offset >= PAGE + 64
            && offset + size <= PAGE + boot.kernel
            && hash_range(image, offset, size)?.as_bytes()
                == digest.strip_suffix(b"\n").unwrap_or(&digest)
            && found.replace(offset).is_some()
        {
            return Err(invalid("Embedded archive matched more than once"));
        }
    }
    found
        .map(|offset| (offset, size))
        .ok_or_else(|| invalid("No embedded archive matches the receipt"))
}

fn inventory(archive: &Path, output: &Path) -> io::Result<usize> {
    let list = File::create_new(output)?;
    let mut gzip = Command::new("gzip")
        .args(["-dc", "--"])
        .arg(archive)
        .stdout(Stdio::piped())
        .spawn()?;
    let cpio = Command::new("cpio")
        .args(["-itv", "--numeric-uid-gid", "--quiet"])
        .env("LC_ALL", "C")
        .stdin(gzip.stdout.take().expect("gzip output is piped"))
        .stdout(list)
        .status();
    let gzip_status = gzip.wait()?;
    if !gzip_status.success() || !cpio?.success() {
        return Err(invalid("Could not list the embedded initramfs"));
    }
    let mut lines = 0;
    let mut line = Vec::new();
    let mut list = BufReader::new(File::open(output)?);
    while list.read_until(b'\n', &mut line)? != 0 {
        lines += 1;
        line.clear();
    }
    Ok(lines)
}

fn write_result(
    image: &mut File,
    boot: &Boot,
    offset: u64,
    size: u64,
    output: &Path,
    receipt: Option<&Path>,
) -> io::Result<()> {
    image.seek(SeekFrom::Start(offset))?;
    let archive = output.join("initramfs.cpio.gz");
    let mut archive_file = File::create_new(&archive)?;
    if io::copy(&mut image.take(size), &mut archive_file)? != size {
        return Err(invalid("Short read from embedded initramfs"));
    }
    drop(archive_file);
    let entries = inventory(&archive, &output.join("initramfs-inventory.txt"))?;
    let boot_hash = hash_range(image, 0, boot.size)?;
    let kernel_hash = hash_range(image, PAGE, boot.kernel)?;
    let initramfs_hash = hash_range(&mut File::open(&archive)?, 0, size)?;
    let report = output.join("receipt.json");
    writeln!(File::create_new(&report)?, concat!(
        "{{\n  \"schema_version\": 1,\n  \"boot_sha256\": \"{}\",\n  \"boot_bytes\": {},\n",
        "  \"kernel_sha256\": \"{}\",\n  \"kernel_bytes\": {},\n  \"external_ramdisk_bytes\": {},\n",
        "  \"signature_bytes\": {},\n  \"initramfs_sha256\": \"{}\",\n  \"initramfs_bytes\": {},\n  \"entries\": {}\n}}"
    ), boot_hash, boot.size, kernel_hash, boot.kernel, boot.external_ramdisk, boot.signature, initramfs_hash, size, entries)?;
    if let Some(receipt) = receipt {
        if read_json(receipt, "-cS", ".boot")? != read_json(&report, "-cS", ".")? {
            return Err(invalid(
                "Embedded initramfs report differs from the receipt",
            ));
        }
    }
    Ok(())
}

fn inspect(args: &[OsString]) -> io::Result<()> {
    let (path, input, output, receipt) = match args {
        [path, input, output] => (path, input, output, false),
        [path, option, input, output] if option == OsStr::new("--receipt") => (path, input, output, true),
        _ => return Err(invalid("Usage: inspect-embedded-initramfs BOOT_IMAGE SYSTEM_MAP NEW_OUTPUT_DIRECTORY or BOOT_IMAGE --receipt MANIFEST NEW_OUTPUT_DIRECTORY")),
    };
    let input = Path::new(input);
    let output = Path::new(output);
    if !Path::new(path).is_file() || !input.is_file() {
        return Err(invalid(
            "Boot image and its inspection input must be regular files",
        ));
    }
    let mut image = File::open(path)?;
    let boot = Boot::read(&mut image)?;
    let (offset, size) = if receipt {
        locate_from_receipt(&mut image, &boot, input)?
    } else {
        locate_from_map(&mut image, &boot, input)?
    };
    DirBuilder::new().mode(0o700).create(output)?;
    let result = write_result(
        &mut image,
        &boot,
        offset,
        size,
        output,
        receipt.then_some(input),
    );
    if result.is_err() {
        for name in [
            "initramfs.cpio.gz",
            "initramfs-inventory.txt",
            "receipt.json",
        ] {
            let _ = fs::remove_file(PathBuf::from(output).join(name));
        }
        let _ = fs::remove_dir(output);
    }
    result
}

fn main() -> ExitCode {
    match inspect(&env::args_os().skip(1).collect::<Vec<_>>()) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
