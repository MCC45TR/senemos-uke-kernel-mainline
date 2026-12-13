// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const BOOT: &str = "senemos-uke-unified.boot.img";
const MANIFEST: &str = "unified-boot-manifest.json";
const RAMDISK: &str = "unified-initramfs.cpio.gz";
const AXION: &str = "axionos-2.9-20261123-uke";

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn cmd(program: impl AsRef<OsStr>) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

fn run(command: &mut Command) -> Result<()> {
    let status = command.status()?;
    if !status.success() {
        return Err(format!(
            "{} failed: {status}",
            command.get_program().to_string_lossy()
        )
        .into());
    }
    Ok(())
}

fn output(command: &mut Command) -> Result<Vec<u8>> {
    let result = command.output()?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {}",
            command.get_program().to_string_lossy(),
            result.status
        )
        .into());
    }
    Ok(result.stdout)
}

fn capture(command: &mut Command) -> Result<String> {
    Ok(String::from_utf8(output(command)?)?
        .trim_end_matches('\n')
        .to_owned())
}

fn sha(path: &Path) -> Result<String> {
    let output = output(cmd("sha256sum").stdin(File::open(path)?))?;
    Ok(std::str::from_utf8(output.get(..64).ok_or("Missing SHA-256 digest")?)?.into())
}

fn path(command: &mut Command) -> Result<PathBuf> {
    let value = output(command)?;
    Ok(PathBuf::from(OsString::from_vec(
        value.strip_suffix(b"\n").ok_or("Malformed path")?.to_vec(),
    )))
}

fn config_checks(config: &str, axion: bool) -> Result<()> {
    let mut command_line = config
        .lines()
        .filter(|line| line.starts_with("CONFIG_CMDLINE="));
    let prefix = "CONFIG_CMDLINE=\"rdinit=/init senemos.boot=unified-v1";
    let body = command_line
        .next()
        .and_then(|line| line.strip_prefix(prefix))
        .and_then(|body| body.strip_suffix('"'))
        .ok_or("The embedded command line is not a unified profile")?;
    if command_line.next().is_some()
        || (!body.is_empty() && (!body.starts_with(' ') || body.len() <= 1))
        || !body
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || b"_,./:= -".contains(&byte))
    {
        return Err("The embedded command line is not a unified profile".into());
    }
    for argument in body.split_ascii_whitespace() {
        if [
            "root=",
            "rootfstype=",
            "rootflags=",
            "rdinit=",
            "resume=",
            "resume_offset=",
            "androidboot.",
            "senemos.",
        ]
        .iter()
        .any(|prefix| argument.starts_with(prefix))
        {
            return Err(format!(
                "Unexpected root or boot metadata in the embedded command line: {argument}"
            )
            .into());
        }
    }
    let require = |flags: &[&str]| -> Result<()> {
        for flag in flags {
            if !config.lines().any(|line| line == format!("CONFIG_{flag}")) {
                return Err(format!("Missing embedded CONFIG_{flag}").into());
            }
        }
        Ok(())
    };
    require(&[
        "ARM64_4K_PAGES=y",
        "CMDLINE_FORCE=y",
        "BOOT_CONFIG=y",
        "BOOT_CONFIG_FORCE=y",
        "INITRAMFS_FORCE=y",
        "MODULE_SIG_FORCE=y",
    ])?;
    if axion {
        require(&[
            "DM_VERITY_FEC=y",
            "DM_SNAPSHOT=m",
            "DM_DEFAULT_KEY=m",
            "QCOMTEE=m",
            "FAT_FS=m",
            "VFAT_FS=m",
            "USB_DWC3=m",
            "USB_DWC3_QCOM=m",
            "USB_CONFIGFS=m",
            "TYPEC_UCSI=m",
            "UCSI_PMIC_GLINK=m",
            "NLS_CODEPAGE_437=y",
            "NLS_ISO8859_1=y",
            "USB_DWC3_DUAL_ROLE=y",
            "USB_CONFIGFS_F_FS=y",
            "USB_ROLE_SWITCH=y",
            "ZRAM=m",
            "ZSMALLOC=y",
        ])?;
    }
    Ok(())
}

fn cpio(input: &Path, member: Option<&str>, destination: &Path, limit: u64) -> Result<()> {
    let file = File::create_new(destination)?;
    let mut gzip = cmd("gzip")
        .args(["-dc", "--"])
        .arg(input)
        .stdout(Stdio::piped())
        .spawn()?;
    let mut cpio = cmd("cpio");
    if let Some(member) = member {
        cpio.args(["-i", "--quiet", "--to-stdout", member]);
    } else {
        cpio.args(["-it", "--quiet"]);
    }
    let mut cpio = match cpio
        .stdin(
            gzip.stdout
                .take()
                .ok_or("Missing compressed archive stream")?,
        )
        .stdout(Stdio::piped())
        .spawn()
    {
        Ok(cpio) => cpio,
        Err(error) => {
            let _ = gzip.wait();
            return Err(error.into());
        }
    };
    let copied = io::copy(
        &mut cpio
            .stdout
            .take()
            .ok_or("Missing cpio stream")?
            .take(limit + 1),
        &mut &file,
    );
    if copied.as_ref().map_or(true, |bytes| *bytes > limit) {
        let _ = cpio.kill();
    }
    let cpio_status = cpio.wait()?;
    let gzip_status = gzip.wait()?;
    if copied? > limit || !cpio_status.success() || !gzip_status.success() {
        return Err("Could not read the complete bounded initramfs member".into());
    }
    Ok(())
}

fn package(root: &Path, args: &[OsString; 5]) -> Result<()> {
    let [packer, tree, build, compose, out] = args;
    let packer = fs::canonicalize(packer)?;
    let tree = fs::canonicalize(tree)?;
    let build = fs::canonicalize(build)?;
    let compose = fs::canonicalize(compose)?;
    let out = path(cmd("realpath").args(["-m", "--"]).arg(out))?;
    let image = build.join("arch/arm64/boot/Image");
    let record = compose.join(MANIFEST);
    let ramdisk = compose.join(RAMDISK);
    if fs::symlink_metadata(&out).is_ok()
        || !image.is_file()
        || fs::metadata(&image)?.len() > 96_464_896
    {
        return Err("Unexpected unified image or output path".into());
    }
    let mut template = out.as_os_str().to_owned();
    template.push(".work.XXXXXXXX");
    let work = Scratch(path(cmd("mktemp").arg("-d").arg(template))?);
    let config = work.0.join("config");
    run(cmd("bash")
        .arg(tree.join("scripts/extract-ikconfig"))
        .arg(&image)
        .stdout(File::create_new(&config)?))?;
    let release = fs::read_to_string(build.join("include/config/kernel.release"))?;
    let release = release.trim_end_matches('\n');
    let expected = capture(cmd("jq").args(["-er", "--arg", "release", release, r#"
        select(.schema_version == 1 and .release_id == $release and .architecture == "aarch64")
        | select([.payloads[].target_os] == ["linux", "android"] and .payloads[0].profile_id == "linux")
        | select(all(.payloads[];
            (.compressed_bytes == (.compressed_bytes | floor) and .compressed_bytes > 0 and .compressed_bytes <= 67108864)
            and (.archive_bytes == (.archive_bytes | floor) and .archive_bytes > 0 and .archive_bytes <= 134217728)
            and (.sha256 | test("^[0-9a-f]{64}$"))
            and (.profile_id | test("^[a-z0-9_-][a-z0-9._-]{0,62}$"))))
        | .initramfs_sha256 | select(test("^[0-9a-f]{64}$"))
    "#]).arg(&record))?;
    if sha(&ramdisk)? != expected {
        return Err("Unified initramfs does not match its manifest".into());
    }
    let axion = capture(
        cmd("jq")
            .args(["-er", ".payloads[1].profile_id"])
            .arg(&record),
    )? == AXION;
    config_checks(&fs::read_to_string(&config)?, axion)?;
    let product = work.0.join("product");
    fs::create_dir(&product)?;
    let boot = product.join(BOOT);
    run(cmd(&packer)
        .args(["create-bootloader-compat"])
        .arg(&image)
        .arg(&boot))?;
    let header = output(cmd(&packer).arg("inspect").arg(&boot))?;
    let mut verifier = cmd("jq").args(["-e", r#".header_version == 4 and .page_size == 4096 and .image_bytes == 100663296 and
        .ramdisk_bytes == 0 and .signature_bytes == 0 and .os_version_encoded == 570425768 and (.avb_footer_present | not)"#])
        .stdin(Stdio::piped()).stdout(Stdio::null()).spawn()?;
    verifier
        .stdin
        .take()
        .ok_or("Missing boot header validator")?
        .write_all(&header)?;
    if !verifier.wait()?.success() {
        return Err("Invalid packed Android v4 header".into());
    }
    let mut file = File::open(&boot)?;
    file.seek(SeekFrom::Start(44))?;
    let mut cmdline = [0; 1536];
    file.read_exact(&mut cmdline)?;
    if cmdline.iter().any(|byte| *byte != 0) {
        return Err("Unexpected outer boot command line".into());
    }
    let readback = work.0.join("readback");
    let helper = env::current_exe()?.with_file_name("inspect-embedded-initramfs");
    run(cmd(helper)
        .arg(&boot)
        .arg(build.join("System.map"))
        .arg(&readback))?;
    let packed = readback.join("initramfs.cpio.gz");
    let boot_record = readback.join("receipt.json");
    run(cmd("cmp").arg("--").arg(ramdisk).arg(&packed))?;
    let embedded = work.0.join("embedded-manifest");
    cpio(&packed, Some(".uke-dispatch/manifest"), &embedded, 4096)?;
    let expected = output(cmd("jq").args(["-r", r#""uke-unified-payloads 1", .release_id,
        (.payloads[] | [.target_os,.profile_id,.compressed_bytes,.archive_bytes,.sha256] | join(" "))"#]).arg(&record))?;
    if fs::read(embedded)? != expected {
        return Err("Embedded dispatcher manifest differs from the build receipt".into());
    }
    for target in ["linux", "android"] {
        let description = capture(cmd("jq").args(["-r", "--arg", "target", target,
            ".payloads[] | select(.target_os == $target) | [.compressed_bytes, .sha256] | @tsv"]).arg(&record))?;
        let (size, hash) = description
            .split_once('\t')
            .ok_or("Invalid dispatcher payload receipt")?;
        let size = size.parse::<u64>()?;
        let payload = work.0.join(format!("{target}.cpio.gz"));
        cpio(
            &packed,
            Some(&format!(".uke-dispatch/{target}.cpio.gz")),
            &payload,
            size,
        )?;
        if fs::metadata(&payload)?.len() != size || sha(&payload)? != hash {
            return Err(format!("Embedded {target} payload differs from the build receipt").into());
        }
        if target == "android" && axion {
            let inventory = work.0.join("android-inventory");
            let load = work.0.join("android-load");
            let prefix = format!("lib/modules/{release}");
            cpio(&payload, None, &inventory, 2_097_152)?;
            cpio(
                &payload,
                Some(&format!("{prefix}/modules.load")),
                &load,
                65_536,
            )?;
            let inventory = fs::read_to_string(inventory)?;
            let load = fs::read_to_string(load)?;
            for name in [
                "kernel/drivers/md/dm-snapshot.ko",
                "kernel/drivers/md/dm-default-key.ko",
                "kernel/drivers/tee/qcomtee/qcomtee.ko",
            ] {
                if !inventory
                    .lines()
                    .any(|line| line == format!("{prefix}/{name}"))
                {
                    return Err(format!("Missing required Axion module {name}").into());
                }
            }
            let required = capture(
                cmd("jq")
                    .args([
                        "-er",
                        ".firmware_filesystem_modules[], .usb.early_modules[], .memory_modules[]",
                    ])
                    .arg(root.join("boot/initramfs/android/axion-uke-20261123.json")),
            )?;
            for module in required.lines() {
                let module = module.strip_suffix(".zst").unwrap_or(module);
                if !inventory
                    .lines()
                    .any(|line| line == format!("{prefix}/{module}"))
                    || !load.lines().any(|line| line == module)
                {
                    return Err(format!("Missing staged or selected Axion module {module}").into());
                }
            }
        }
    }
    let dispatcher = work.0.join("dispatcher");
    cpio(&packed, Some("init"), &dispatcher, 67_108_864)?;
    let elf = capture(cmd("readelf").arg("-hW").arg(&dispatcher))?;
    let headers = capture(cmd("readelf").arg("-lW").arg(&dispatcher))?;
    let dynamic = capture(cmd("readelf").arg("-dW").arg(&dispatcher))?;
    if !elf.lines().any(|line| {
        line.trim_start()
            .strip_prefix("Machine:")
            .is_some_and(|value| value.trim() == "AArch64")
    }) || !elf.lines().any(|line| {
        line.trim_start()
            .strip_prefix("Data:")
            .is_some_and(|value| value.contains("little endian"))
    }) || !headers.contains("LOAD")
        || headers.contains("INTERP")
        || dynamic.contains("NEEDED")
    {
        return Err("Expected a static little-endian AArch64 dispatcher".into());
    }
    if capture(cmd("jq").args(["-er", ".kernel_sha256"]).arg(&boot_record))? != sha(&image)? {
        return Err("Packed kernel differs from Image input".into());
    }
    let modules = build.join("modules.sha256");
    let certificate = build.join("module-signing.x509");
    if fs::metadata(&modules)?.len() == 0 {
        return Err("Empty kernel module inventory".into());
    }
    run(cmd("openssl")
        .args(["x509", "-inform", "DER", "-in"])
        .arg(&certificate)
        .arg("-noout"))?;
    run(cmd("jq").args(["--slurpfile", "boot"]).arg(boot_record)
        .args(["--arg", "module_inventory_sha256", &sha(&modules)?, "--arg", "module_certificate_sha256", &sha(&certificate)?,
            "--arg", "dispatcher_sha256", &sha(&dispatcher)?, "--arg", "config_sha256", &sha(&config)?, r#"
                . + {boot: $boot[0], module_inventory_sha256: $module_inventory_sha256,
                     module_certificate_sha256: $module_certificate_sha256, config_sha256: $config_sha256,
                     dispatcher_sha256: $dispatcher_sha256}"#])
        .arg(record).stdout(File::create_new(product.join(MANIFEST))?))?;
    run(cmd("sha256sum")
        .current_dir(&product)
        .args([BOOT, MANIFEST])
        .stdout(File::create_new(product.join("SHA256SUMS"))?))?;
    run(cmd("mv")
        .args(["-T", "--no-clobber", "--"])
        .arg(&product)
        .arg(&out))?;
    if product.exists() {
        return Err("Unified package output already exists".into());
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [root, args @ ..] = args.as_slice() else {
        return ExitCode::from(2);
    };
    let Ok(args) = <&[OsString; 5]>::try_from(args) else {
        eprintln!("Usage: package-unified BOOT_IMAGE_TOOL PREPARED_LINUX_TREE BUILD_OUTPUT COMPOSED_INITRAMFS NEW_OUTPUT_DIRECTORY");
        return ExitCode::from(2);
    };
    match package(Path::new(root), args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
