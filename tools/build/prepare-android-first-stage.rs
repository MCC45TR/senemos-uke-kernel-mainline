// SPDX-License-Identifier: MIT
use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::ffi::OsString;
use std::fs::{self, File};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::os::unix::ffi::OsStringExt;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const ARCHIVE_LIMIT: u64 = 134_217_728;

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn command(program: &str) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

fn check(command: &mut Command) -> Result<()> {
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

fn path_output(command: &mut Command) -> Result<PathBuf> {
    let bytes = output(command)?;
    Ok(PathBuf::from(OsString::from_vec(
        bytes
            .strip_suffix(b"\n")
            .ok_or("Malformed returned path")?
            .to_vec(),
    )))
}

fn sha(path: &Path) -> Result<String> {
    let hash = output(command("sha256sum").stdin(File::open(path)?))?;
    Ok(std::str::from_utf8(hash.get(..64).ok_or("Missing file digest")?)?.into())
}

fn read_at<const N: usize>(file: &mut File, offset: u64) -> Result<[u8; N]> {
    let mut result = [0; N];
    file.seek(SeekFrom::Start(offset))?;
    file.read_exact(&mut result)?;
    Ok(result)
}

fn ramdisk(input: &Path, out: &Path, size: u64) -> Result<()> {
    let mut input = File::open(input)?;
    if !(4096..=8_388_608).contains(&size)
        || &read_at::<8>(&mut input, 0)? != b"ANDROID!"
        || u32::from_le_bytes(read_at(&mut input, 8)?) != 0
        || u32::from_le_bytes(read_at(&mut input, 40)?) != 4
        || u32::from_le_bytes(read_at(&mut input, 20)?) != 1584
    {
        return Err("Expected a generic Android boot v4 ramdisk container".into());
    }
    let bytes = u64::from(u32::from_le_bytes(read_at(&mut input, 12)?));
    if bytes == 0 || bytes > size - 4096 {
        return Err("Invalid Android ramdisk size".into());
    }
    input.seek(SeekFrom::Start(4096))?;
    if io::copy(&mut input.take(bytes), &mut File::create_new(out)?)? != bytes {
        return Err("Truncated Android ramdisk".into());
    }
    Ok(())
}

fn decode(input: &Path, archive: &Path) -> Result<(&'static str, u64)> {
    let magic = read_at::<6>(&mut File::open(input)?, 0)?;
    let (mut decoder, codec) = if magic.starts_with(b"\x1f\x8b\x08") {
        let mut decoder = command("gzip");
        decoder.args(["-dc", "--"]);
        (decoder, "gzip")
    } else if magic.starts_with(b"\x02\x21\x4c\x18") || magic.starts_with(b"\x04\x22\x4d\x18") {
        let mut decoder = command("lz4");
        decoder.args(["-dc", "--"]);
        (decoder, "lz4")
    } else if &magic == b"070701" {
        let mut decoder = command("cat");
        decoder.arg("--");
        (decoder, "newc")
    } else {
        return Err("Unsupported Android ramdisk compression".into());
    };
    let mut target = File::create_new(archive)?;
    let mut child = decoder.arg(input).stdout(Stdio::piped()).spawn()?;
    let size = io::copy(
        &mut child
            .stdout
            .take()
            .ok_or("Missing archive stream")?
            .take(ARCHIVE_LIMIT + 1),
        &mut target,
    );
    if size.as_ref().map_or(true, |bytes| *bytes > ARCHIVE_LIMIT) {
        let _ = child.kill();
    }
    let status = child.wait()?;
    let size = size?;
    if !status.success() || !(1..=ARCHIVE_LIMIT).contains(&size) {
        return Err("Invalid Android ramdisk or archive exceeds its size limit".into());
    }
    Ok((codec, size))
}

fn verify_fstab(fstab: &str) -> Result<()> {
    let mut filesystem = BTreeSet::new();
    let mut chains = BTreeMap::new();
    for line in fstab.lines() {
        let fields: Vec<_> = line.split_ascii_whitespace().collect();
        if fields.first().is_none_or(|field| field.starts_with('#')) {
            continue;
        }
        let Some(&mount) = fields.get(1) else {
            continue;
        };
        if !matches!(mount, "/system" | "/vendor" | "/product") {
            continue;
        }
        let [device, _, kind, _, options] = fields.as_slice() else {
            return Err(format!("Invalid Android fstab row for {mount}").into());
        };
        let options: Vec<_> = options.split(',').collect();
        if *device != &mount[1..]
            || !matches!(*kind, "erofs" | "ext4")
            || !filesystem.insert((mount, *kind))
            || !["logical", "first_stage_mount", "slotselect"]
                .iter()
                .all(|flag| options.contains(flag))
        {
            return Err(format!("Unexpected Android fstab flags for {mount}").into());
        }
        let mut avb = None;
        let mut keys = None;
        for option in options {
            if option == "avb" || option.starts_with("avb=") {
                if avb.replace(option).is_some()
                    || option.strip_prefix("avb=").is_some_and(|chain| {
                        chain.is_empty()
                            || !chain
                                .bytes()
                                .all(|byte| byte.is_ascii_alphanumeric() || byte == b'_')
                    })
                {
                    return Err(format!("Invalid Android AVB chain for {mount}").into());
                }
            }
            if let Some(path) = option.strip_prefix("avb_keys=") {
                if path.is_empty() || keys.replace(path).is_some() {
                    return Err(format!("Invalid Android AVB keys for {mount}").into());
                }
            }
        }
        let avb = avb.ok_or("Missing Android AVB chain")?;
        if chains
            .insert(mount, (avb, keys))
            .is_some_and(|prior| prior != (avb, keys))
        {
            return Err(format!("Conflicting Android AVB chains for {mount}").into());
        }
    }
    if chains.len() != 3 {
        return Err("Android fstab is missing a first-stage AVB chain".into());
    }
    Ok(())
}

fn prepare(args: &[OsString; 5]) -> Result<()> {
    let [role, inspector, input, digest, output_path] = args;
    let role = role
        .to_str()
        .filter(|role| matches!(*role, "combined" | "generic-init-boot"))
        .ok_or("Invalid Android first-stage role")?;
    let inspector = fs::canonicalize(inspector)?;
    let input = fs::canonicalize(input)?;
    let output_path = path_output(command("realpath").args(["-m", "--"]).arg(output_path))?;
    let expected = digest.to_str().ok_or("Invalid input SHA-256")?;
    let meta = fs::metadata(&input)?;
    if !meta.is_file()
        || !(1..=67_108_864).contains(&meta.len())
        || fs::metadata(&inspector)?.permissions().mode() & 0o111 == 0
        || fs::symlink_metadata(&output_path).is_ok()
        || sha(&input)? != expected
    {
        return Err("Unexpected Android first-stage inputs or digest".into());
    }
    let mut pattern = output_path.as_os_str().to_owned();
    pattern.push(".work.XXXXXXXX");
    let work = Scratch(path_output(command("mktemp").arg("-d").arg(pattern))?);
    let compressed = if role == "generic-init-boot" {
        let path = work.0.join("ramdisk");
        ramdisk(&input, &path, meta.len())?;
        path
    } else {
        input
    };
    let archive = work.0.join("archive");
    let (codec, archive_size) = decode(&compressed, &archive)?;
    let result = work.0.join("result");
    fs::create_dir(&result)?;
    let payload = result.join("first-stage.cpio.gz");
    check(
        command("gzip")
            .args(["-n", "-9"])
            .stdin(File::open(&archive)?)
            .stdout(File::create_new(&payload)?),
    )?;
    let compressed_size = fs::metadata(&payload)?.len().to_string();
    let archive_size = archive_size.to_string();
    let hash = sha(&payload)?;
    check(
        Command::new(&inspector)
            .env("LC_ALL", "C")
            .arg("--inspect-android")
            .arg(&payload)
            .args([&compressed_size, &archive_size, &hash]),
    )?;
    let init = work.0.join("init");
    check(
        command("cpio")
            .args(["-i", "--quiet", "--to-stdout", "init"])
            .stdin(File::open(&archive)?)
            .stdout(File::create_new(&init)?),
    )?;
    let headers = output(command("readelf").arg("-lW").arg(&init))?;
    let dynamic = output(command("readelf").arg("-dW").arg(&init))?;
    let headers = std::str::from_utf8(&headers)?;
    if !headers.contains("LOAD")
        || headers.contains("INTERP")
        || std::str::from_utf8(&dynamic)?.contains("NEEDED")
    {
        return Err("Expected a static first-stage Android init".into());
    }
    if role == "combined" {
        let fstab = output(
            command("cpio")
                .args([
                    "-i",
                    "--quiet",
                    "--to-stdout",
                    "first_stage_ramdisk/fstab.qcom",
                ])
                .stdin(File::open(&archive)?),
        )?;
        verify_fstab(std::str::from_utf8(&fstab)?)?;
    }
    let receipt = File::create_new(result.join("android-ramdisk.json"))?;
    check(
        command("jq")
            .args([
                "-n",
                "--arg",
                "role",
                role,
                "--arg",
                "codec",
                codec,
                "--arg",
                "input_sha256",
                expected,
                "--arg",
                "payload_sha256",
                &hash,
                "--argjson",
                "compressed_bytes",
                &compressed_size,
                "--argjson",
                "archive_bytes",
                &archive_size,
                r#"{schema_version:1, role:$role, input_compression:$codec, architecture:"aarch64",
          input_sha256:$input_sha256, payload_sha256:$payload_sha256,
          compressed_bytes:$compressed_bytes, archive_bytes:$archive_bytes}"#,
            ])
            .stdout(receipt),
    )?;
    check(
        command("mv")
            .args(["-T", "--no-clobber"])
            .arg(&result)
            .arg(output_path),
    )?;
    if result.exists() {
        return Err("Output directory already exists".into());
    }
    Ok(())
}

fn workdir(output_path: &Path) -> Result<Scratch> {
    if fs::symlink_metadata(output_path).is_ok() {
        return Err("Output directory already exists".into());
    }
    let mut pattern = output_path.as_os_str().to_owned();
    pattern.push(".work.XXXXXXXX");
    Ok(Scratch(path_output(
        command("mktemp").args(["-d", "--"]).arg(pattern),
    )?))
}

fn publish(result: &Path, output: &Path) -> Result<()> {
    check(
        command("mv")
            .args(["-T", "--no-clobber", "--"])
            .arg(result)
            .arg(output),
    )?;
    if result.exists() {
        return Err("Output directory already exists".into());
    }
    Ok(())
}

fn checked_input(path: &Path, limit: u64, digest: &str) -> Result<u64> {
    let meta = fs::metadata(path)?;
    if !meta.is_file() || !(1..=limit).contains(&meta.len()) || sha(path)? != digest {
        return Err("Unexpected input size, type or digest".into());
    }
    Ok(meta.len())
}

fn overlay_list(root: &Path, version_dir: &str, destination: &Path) -> Result<String> {
    let listing =
        output(
            command("find")
                .arg(root)
                .args(["-mindepth", "1", "-printf", "%y %P\\0"]),
        )?;
    let mut entries = listing
        .split(|byte| *byte == 0)
        .filter(|entry| !entry.is_empty())
        .collect::<Vec<_>>();
    entries.sort();
    let mut overlay = File::create_new(destination)?;
    writeln!(
        overlay,
        "file /first_stage_ramdisk/fstab.qcom fstab 0644 0 0"
    )?;
    let mut files = BTreeSet::new();
    let kernel = format!("{version_dir}/kernel");
    for entry in entries {
        let (kind, path) = std::str::from_utf8(entry)?
            .split_once(' ')
            .ok_or("Invalid module path record")?;
        if !path
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || b"_+./-".contains(&byte))
        {
            return Err("Invalid first-stage module path".into());
        }
        let valid_dir = matches!(path, "lib" | "lib/modules")
            || path == version_dir
            || path == kernel
            || path
                .strip_prefix(&kernel)
                .is_some_and(|suffix| suffix.starts_with('/'));
        let valid_file = path.strip_prefix(version_dir).is_some_and(|suffix| {
            matches!(
                suffix,
                "/modules.alias"
                    | "/modules.blocklist"
                    | "/modules.dep"
                    | "/modules.load"
                    | "/modules.options"
                    | "/modules.softdep"
            )
        }) || (path
            .strip_prefix(&kernel)
            .is_some_and(|suffix| suffix.starts_with('/'))
            && path.ends_with(".ko"));
        match kind {
            "d" if valid_dir => writeln!(overlay, "dir /{path} 0755 0 0")?,
            "f" if valid_file => {
                writeln!(overlay, "file /{path} module-root/{path} 0644 0 0")?;
                files.insert(path);
            }
            _ => return Err(format!("Unexpected first-stage module entry: {path}").into()),
        }
    }
    let mut digests = String::new();
    for path in files {
        digests.push_str(&format!("{}  {path}\n", sha(&root.join(path))?));
    }
    Ok(digests)
}

fn module_names(path: &Path) -> Result<Vec<String>> {
    let mut seen = BTreeSet::new();
    let mut names = Vec::new();
    for line in fs::read_to_string(path)?.lines() {
        let name = line.rsplit('/').next().unwrap_or(line);
        let name = name.strip_suffix(".ko").unwrap_or(name).replace('-', "_");
        if name.is_empty()
            || name.len() > 55
            || !name
                .bytes()
                .all(|byte| byte.is_ascii_alphanumeric() || byte == b'_')
            || !seen.insert(name.clone())
        {
            return Err("Unexpected first-stage module name".into());
        }
        names.push(name);
    }
    if !(1..=64).contains(&names.len()) {
        return Err("Unexpected first-stage module name count".into());
    }
    Ok(names)
}

fn valid_release(release: &str) -> bool {
    let Some((version, local)) = release.split_once('-') else {
        return false;
    };
    let Some(revision) = local.strip_suffix("-unstable") else {
        return false;
    };
    let version = version.split('.').collect::<Vec<_>>();
    version.len() == 3
        && version
            .iter()
            .chain([&revision])
            .all(|part| !part.is_empty() && part.bytes().all(|byte| byte.is_ascii_digit()))
        && !revision.starts_with('0')
}

fn assemble(args: &[OsString; 9]) -> Result<()> {
    let [generator, inspector, generic, generic_hash, fstab, fstab_hash, staged, release, output_path] =
        args;
    let generator = fs::canonicalize(generator)?;
    let inspector = fs::canonicalize(inspector)?;
    let generic = fs::canonicalize(generic)?;
    let fstab = fs::canonicalize(fstab)?;
    let staged = fs::canonicalize(staged)?;
    let output_path = path_output(command("realpath").args(["-m", "--"]).arg(output_path))?;
    let release = release
        .to_str()
        .filter(|release| valid_release(release))
        .ok_or("Invalid Android first-stage kernel release")?;
    let generic_hash = generic_hash
        .to_str()
        .ok_or("Invalid generic ramdisk digest")?;
    let fstab_hash = fstab_hash.to_str().ok_or("Invalid product fstab digest")?;
    let version_dir = format!("lib/modules/{release}");
    let source_modules = staged.join("ramdisk");
    let source_version = source_modules.join(&version_dir);
    if fs::canonicalize(&source_version)? != source_version {
        return Err("Module tree resolves outside the staged root".into());
    }
    let size = output(command("du").args(["-sb", "--"]).arg(&source_modules))?;
    let size = std::str::from_utf8(&size)?
        .split_ascii_whitespace()
        .next()
        .ok_or("Missing module tree size")?
        .parse::<u64>()?;
    if size > 67_108_864 {
        return Err("Staged module tree exceeds the budget".into());
    }
    let work = workdir(&output_path)?;
    let generic_copy = work.0.join("generic.cpio.gz");
    let fstab_copy = work.0.join("fstab");
    for (input, copy) in [(&generic, &generic_copy), (&fstab, &fstab_copy)] {
        check(
            command("cp")
                .args(["--reflink=auto", "--"])
                .arg(input)
                .arg(copy),
        )?;
    }
    let compressed = checked_input(&generic_copy, 67_108_864, generic_hash)?;
    checked_input(&fstab_copy, 65_536, fstab_hash)?;
    let local_modules = work.0.join("module-root");
    check(
        command("cp")
            .args(["-a", "--reflink=auto", "--"])
            .arg(source_modules)
            .arg(&local_modules),
    )?;
    let local_version = local_modules.join(&version_dir);
    for file in ["modules.load", "modules.dep"] {
        if fs::metadata(local_version.join(file))?.len() == 0 {
            return Err(format!("Empty staged {file}").into());
        }
    }
    let archive = work.0.join("generic.raw");
    let (_, size) = decode(&generic_copy, &archive)?;
    let trailer = output(
        Command::new(&inspector)
            .arg("--android-trailer-offset")
            .arg(&generic_copy)
            .args([
                compressed.to_string(),
                size.to_string(),
                generic_hash.into(),
            ]),
    )?;
    let trailer = std::str::from_utf8(&trailer)?
        .trim_end_matches('\n')
        .parse::<u64>()?;
    if trailer == 0 || trailer >= size || trailer % 4 != 0 {
        return Err("Invalid Android archive trailer offset".into());
    }
    let overlay = work.0.join("overlay.list");
    let hash_list = overlay_list(&local_modules, &version_dir, &overlay)?;
    if hash_list.as_bytes() != fs::read(staged.join("ramdisk.sha256"))? {
        return Err("Staged module tree differs from its inventory".into());
    }
    let combined = work.0.join("combined.cpio");
    let mut merged = File::create_new(&combined)?;
    if io::copy(&mut File::open(archive)?.take(trailer), &mut merged)? != trailer {
        return Err("Truncated generic archive".into());
    }
    check(
        Command::new(generator)
            .current_dir(&work.0)
            .env("LC_ALL", "C")
            .args(["-t", "0", "overlay.list"])
            .stdout(merged),
    )?;
    let result = work.0.join("result");
    prepare(&[
        "combined".into(),
        inspector.into(),
        combined.clone().into(),
        sha(&combined)?.into(),
        result.clone().into(),
    ])?;
    let inventory = work.0.join("ramdisk.sha256");
    fs::write(&inventory, hash_list)?;
    let names = module_names(&local_version.join("modules.load"))?;
    let names = format!(
        "[{}]",
        names
            .iter()
            .map(|name| format!("\"{name}\""))
            .collect::<Vec<_>>()
            .join(",")
    );
    let receipt = result.join("android-ramdisk.json");
    let extended = output(command("jq").args(["--arg", "release_id", release, "--arg", "generic_sha256", generic_hash,
        "--arg", "fstab_sha256", fstab_hash, "--arg", "module_ramdisk_sha256", &sha(&inventory)?,
        "--argjson", "first_stage_module_names", &names,
        ". + {$release_id, $generic_sha256, $fstab_sha256, $module_ramdisk_sha256, $first_stage_module_names}"])
        .arg(&receipt))?;
    fs::write(receipt, extended)?;
    publish(&result, &output_path)
}

fn jq_string(path: &Path, expression: &str) -> Result<String> {
    let bytes = output(command("jq").args(["-er", expression]).arg(path))?;
    let value = std::str::from_utf8(&bytes)?
        .strip_suffix('\n')
        .ok_or("Missing jq output")?;
    if value.is_empty() || value.contains('\n') {
        return Err("Expected one manifest field".into());
    }
    Ok(value.into())
}

fn axion_fstab(input: &str) -> Result<String> {
    let mut filesystem = BTreeSet::new();
    let mut prepared = String::new();
    for line in input.lines() {
        let fields = line.split_ascii_whitespace().collect::<Vec<_>>();
        if fields.first() == Some(&"system") && fields.get(1) == Some(&"/system") {
            let [_, _, kind, _, options] = fields.as_slice() else {
                return Err("Unexpected AxionOS /system fstab row".into());
            };
            let Some((stripped, keys)) = line.rsplit_once(",avb_keys=") else {
                return Err("Missing pinned AxionOS /system AVB key option".into());
            };
            if !matches!(*kind, "erofs" | "ext4")
                || !filesystem.insert(*kind)
                || !options
                    .split(',')
                    .any(|option| option == "avb=vbmeta_system")
                || keys.is_empty()
                || keys
                    .bytes()
                    .any(|byte| byte == b',' || byte.is_ascii_whitespace())
            {
                return Err(
                    "Unexpected AxionOS /system AVB configuration in the pinned fstab".into(),
                );
            }
            prepared.push_str(stripped);
        } else {
            prepared.push_str(line);
        }
        prepared.push('\n');
    }
    if filesystem.len() != 2 {
        return Err("Expected AxionOS EROFS and ext4 /system entries".into());
    }
    Ok(prepared)
}

fn build_axion(lock: &Path, args: &[OsString; 9]) -> Result<()> {
    let [generator, inspector, tree, modules, inventory, certificate, release, inputs, output_path] =
        args;
    let inputs = fs::canonicalize(inputs)?;
    let inventory = fs::canonicalize(inventory)?;
    let certificate = fs::canonicalize(certificate)?;
    let output_path = path_output(command("realpath").args(["-m", "--"]).arg(output_path))?;
    let release = release
        .to_str()
        .filter(|release| valid_release(release))
        .ok_or("Invalid AxionOS kernel release")?;
    let profile = jq_string(lock, ".profile_id")?;
    let init_hash = jq_string(lock, r#".files["init_boot.img"]"#)?;
    let donor_hash = jq_string(lock, r#".files["fstab.qcom"]"#)?;
    let init = inputs.join("init_boot.img");
    let donor = inputs.join("fstab.qcom");
    for input in [&init, &donor] {
        if !fs::symlink_metadata(input)?.is_file() {
            return Err("Expected a pinned regular AxionOS input".into());
        }
    }
    let work = workdir(&output_path)?;
    let donor_copy = work.0.join("donor-fstab");
    fs::copy(donor, &donor_copy)?;
    checked_input(&donor_copy, 65_536, &donor_hash)?;
    let fstab = work.0.join("fstab");
    fs::write(&fstab, axion_fstab(&fs::read_to_string(&donor_copy)?)?)?;
    let generic = work.0.join("generic");
    prepare(&[
        "generic-init-boot".into(),
        inspector.clone(),
        init.into(),
        init_hash.into(),
        generic.clone().into(),
    ])?;
    let generic_hash = jq_string(&generic.join("android-ramdisk.json"), ".payload_sha256")?;
    let manifest = work.0.join("storage.json");
    check(command("jq").args(["-n", "--arg", "release_id", release,
        "--arg", "module_inventory_sha256", &sha(&inventory)?,
        "--arg", "module_certificate_sha256", &sha(&certificate)?,
        r#"{schema_version:1, architecture:"aarch64", $release_id, $module_inventory_sha256, $module_certificate_sha256}"#])
        .stdout(File::create_new(&manifest)?))?;
    let load = work.0.join("early-modules");
    let mut file = File::create_new(&load)?;
    for module in [
        "dm-mod",
        "dm-bufio",
        "dm-verity",
        "dm-snapshot",
        "dm-default-key",
    ] {
        writeln!(file, "kernel/drivers/md/{module}.ko.zst")?;
    }
    writeln!(
        file,
        concat!(
            "kernel/drivers/phy/qualcomm/phy-qcom-qmp-ufs.ko.zst\n",
            "kernel/drivers/soc/qcom/qcom_ice.ko.zst\n",
            "kernel/drivers/ufs/host/ufs-qcom.ko.zst\n",
            "kernel/drivers/tee/qcomtee/qcomtee.ko.zst"
        )
    )?;
    file.write_all(&output(
        command("jq")
            .args([
                "-er",
                ".firmware_filesystem_modules[], .usb.early_modules[], .memory_modules[]",
            ])
            .arg(lock),
    )?)?;
    drop(file);
    let staged = work.0.join("modules");
    let helper = env::current_exe()?.with_file_name("stage-boot-modules");
    check(
        Command::new(helper)
            .arg("first-stage")
            .arg(tree)
            .arg(Path::new(tree).join("native-profile/tests/kernel-module-signatures-contract.sh"))
            .arg(modules)
            .arg(inventory)
            .arg(certificate)
            .arg(manifest)
            .arg(load)
            .arg(&staged),
    )?;
    let result = work.0.join("result");
    assemble(&[
        generator.clone(),
        inspector.clone(),
        generic.join("first-stage.cpio.gz").into(),
        generic_hash.into(),
        fstab.clone().into(),
        sha(&fstab)?.into(),
        staged.into(),
        release.into(),
        result.clone().into(),
    ])?;
    let receipt = result.join("android-ramdisk.json");
    let extended = output(command("jq").args(["--arg", "profile_id", &profile, "--arg", "donor_fstab_sha256", &donor_hash, "--slurpfile", "lock"])
        .arg(lock).arg(r#"
            . + {$profile_id, $donor_fstab_sha256, ota_sha256:$lock[0].ota_sha256, storage_admission:"uke-separate-fedora-v1",
                 persist_block_readonly:true,
                 snapshot_backend:$lock[0].snapshot_backend, metadata_encryption:$lock[0].metadata_encryption,
                 tee_driver:$lock[0].tee_driver, usb_udc:$lock[0].usb.udc,
                 firmware_filesystem_modules:$lock[0].firmware_filesystem_modules,
                 memory_modules:$lock[0].memory_modules}
        "#).arg(&receipt))?;
    fs::write(receipt, extended)?;
    publish(&result, &output_path)
}

fn main() -> ExitCode {
    let args = env::args_os().skip(1).collect::<Vec<_>>();
    let result = match args.as_slice() {
        [mode, args @ ..] if mode == "--assemble" && args.len() == 9 => {
            assemble(args.try_into().expect("matched nine arguments"))
        }
        [mode, lock, args @ ..] if mode == "--axion" && args.len() == 9 => build_axion(
            Path::new(lock),
            args.try_into().expect("matched nine arguments"),
        ),
        args if args.len() == 5 => prepare(args.try_into().expect("matched five arguments")),
        _ => {
            eprintln!("Usage: prepare-android-first-stage combined|generic-init-boot INSPECTOR INPUT INPUT_SHA256 NEW_OUTPUT_DIRECTORY");
            return ExitCode::from(2);
        }
    };
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
