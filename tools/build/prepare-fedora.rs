// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::OsString;
use std::fs::{self, File};
use std::io::{self, Write};
use std::os::unix::ffi::OsStringExt;
use std::os::unix::fs::{symlink, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const ROOT_GUARD: &str = "usr/libexec/uke-root-guard";
const OBSERVER: &str = "usr/libexec/uke-observe-fedora-root";
const OBSERVER_UNIT: &str = "uke-unified-fedora-root.service";
const ROOT_WANTS: &str = "usr/lib/systemd/system/initrd-root-fs.target.wants";
const UNITS: &str = "usr/lib/systemd/system";
const ROOT_DROPIN: &str = "usr/lib/systemd/system/uke-root-guard.service.d";
const GENERATORS: &str = "etc/systemd/system-generators";
const FSCK_ORDER: &str = "usr/lib/systemd/system/systemd-fsck@.service.d";
const INPUTS: &[(&str, &str)] = &[
    (
        "ec0fdd320d0cd640bab04a6f2e307db48814d7456e8b6fe6c52291684b8c586f",
        ROOT_GUARD,
    ),
    (
        "f5cfc874f76963518588ecdd7bf3ba85b389b5c07fc4d43ae4d82ffddda68903",
        "usr/lib/systemd/system/uke-root-guard.service",
    ),
    (
        "f2a73b0d9df3f9be06854305abccc7a1f63f7055c98b554ec4bb993a9f645afb",
        "usr/lib/systemd/system/uke-root-guard.service.d/60-uke-super.conf",
    ),
    (
        "650a6db2a3ea31bae3c8f07fe190df46d6fef97b9006b3b7b7203d9ad620f483",
        "usr/lib/systemd/system/uke-userdata-grow.service",
    ),
    (
        "9ef981741e917bea7440efccf8e1f6dc2caafa47c5b4e062c877b31b379d85d1",
        "usr/lib/systemd/system/systemd-fsck@.service",
    ),
    (
        "9cde509a2e56c67e3d8751b87a69e4672416e1f66573036074bae7564446e2c3",
        "etc/cmdline.d/10-default.conf",
    ),
];
const POSTIMAGE: &str = "3510ffee70b222f06e9ce559463b57c760a78c8526a8002c5113edc8ac6f74db";

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn command(program: &str, root: &Path) -> Command {
    let mut child = Command::new(program);
    child.current_dir(root).env("LC_ALL", "C");
    child
}

fn check(process: &mut Command) -> Result<()> {
    let status = process.status()?;
    if !status.success() {
        return Err(format!(
            "{} failed: {status}",
            process.get_program().to_string_lossy()
        )
        .into());
    }
    Ok(())
}

fn output(process: &mut Command) -> Result<Vec<u8>> {
    let result = process.output()?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            result.status
        )
        .into());
    }
    Ok(result.stdout)
}

fn path_output(process: &mut Command) -> Result<PathBuf> {
    let result = output(process)?;
    let bytes = result.strip_suffix(b"\n").ok_or("Malformed path output")?;
    Ok(PathBuf::from(OsString::from_vec(bytes.to_vec())))
}

fn verify_inputs(root: &Path) -> Result<()> {
    for directory in [
        "etc/cmdline.d",
        "etc/systemd",
        "usr/libexec",
        UNITS,
        "usr/lib/systemd/system/sysroot.mount.requires",
        ROOT_WANTS,
        ROOT_DROPIN,
    ] {
        let resolved = path_output(command("realpath", root).args(["-m", "--", directory]))?;
        if resolved != root.join(directory) {
            return Err(format!("Unexpected staged directory link: {directory}").into());
        }
    }
    let mut hashes = command("sha256sum", root)
        .args(["-c", "--strict", "--quiet", "-"])
        .stdin(Stdio::piped())
        .spawn()?;
    let mut input = hashes.stdin.take().ok_or("Missing checksum input")?;
    let written = (|| -> Result<()> {
        for (digest, path) in INPUTS {
            if !fs::symlink_metadata(root.join(path))?.is_file() {
                return Err(format!("Unexpected staged file: {path}").into());
            }
            writeln!(input, "{digest}  {path}")?;
        }
        Ok(())
    })();
    drop(input);
    let verified = hashes.wait()?;
    written?;
    if !verified.success() {
        return Err("Fedora ramdisk inputs do not match the pinned files".into());
    }
    for unit in ["uke-root-guard.service", "uke-userdata-grow.service"] {
        if fs::read_link(root.join(UNITS).join("sysroot.mount.requires").join(unit))?
            != Path::new("..").join(unit)
        {
            return Err(format!("Unexpected dependency link for {unit}").into());
        }
    }
    for (dir, expected) in [
        (ROOT_DROPIN, "60-uke-super.conf"),
        ("etc/cmdline.d", "10-default.conf"),
    ] {
        let members = fs::read_dir(root.join(dir))?.collect::<io::Result<Vec<_>>>()?;
        if members.len() != 1 || members[0].file_name() != expected {
            return Err(format!("Unexpected files in {dir}").into());
        }
    }
    let unit = format!("{UNITS}/{OBSERVER_UNIT}");
    let link = format!("{ROOT_WANTS}/{OBSERVER_UNIT}");
    for absent in [
        OBSERVER,
        &unit,
        &link,
        "etc/cmdline",
        "etc/fstab",
        "etc/crypttab",
        FSCK_ORDER,
        GENERATORS,
    ] {
        match fs::symlink_metadata(root.join(absent)) {
            Err(error) if error.kind() == io::ErrorKind::NotFound => {}
            Err(error) => return Err(error.into()),
            Ok(_) => return Err(format!("Unexpected existing path {absent}").into()),
        }
    }
    Ok(())
}

fn patch_guard(root: &Path, assets: &Path) -> Result<()> {
    let patch = path_output(
        command("mktemp", root)
            .arg("--")
            .arg(root.join(".unified-root-guard.XXXXXXXX")),
    )?;
    let result = (|| -> Result<()> {
        check(
            command("patch", root)
                .args(["-s", "-o"])
                .arg(&patch)
                .arg(ROOT_GUARD)
                .arg(assets.join("root-guard.patch")),
        )?;
        let digest = output(command("sha256sum", root).stdin(File::open(&patch)?))?;
        if digest.get(..64) != Some(POSTIMAGE.as_bytes()) {
            return Err("Unexpected unified root guard postimage".into());
        }
        check(command("sh", root).arg("-n").arg(&patch))?;
        fs::set_permissions(&patch, fs::Permissions::from_mode(0o755))?;
        fs::rename(&patch, root.join(ROOT_GUARD))?;
        Ok(())
    })();
    if result.is_err() {
        let _ = fs::remove_file(patch);
    }
    result
}

fn prepare(root: &Path, assets: &Path) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let assets = fs::canonicalize(assets)?;
    if root == Path::new("/") || !root.is_dir() {
        return Err("Expected a staged Fedora root directory".into());
    }
    verify_inputs(&root)?;
    check(
        command("sh", &root)
            .arg("-n")
            .arg(assets.join("observe-fedora-root.sh")),
    )?;
    patch_guard(&root, &assets)?;
    fs::remove_file(root.join(ROOT_DROPIN).join("60-uke-super.conf"))?;
    fs::remove_file(
        root.join(UNITS)
            .join("sysroot.mount.requires/uke-userdata-grow.service"),
    )?;
    fs::remove_dir(root.join(ROOT_DROPIN))?;
    check(
        command("install", &root)
            .arg("-Dm644")
            .arg(assets.join("40-uke-root-admission.conf"))
            .arg(root.join(FSCK_ORDER).join("40-uke-root-admission.conf")),
    )?;
    check(
        command("install", &root)
            .arg("-m755")
            .arg(assets.join("observe-fedora-root.sh"))
            .arg(root.join(OBSERVER)),
    )?;
    check(
        command("install", &root)
            .arg("-m644")
            .arg(assets.join(OBSERVER_UNIT))
            .arg(root.join(UNITS).join(OBSERVER_UNIT)),
    )?;
    fs::create_dir_all(root.join(ROOT_WANTS))?;
    symlink(
        Path::new("..").join(OBSERVER_UNIT),
        root.join(ROOT_WANTS).join(OBSERVER_UNIT),
    )?;
    fs::create_dir(root.join(GENERATORS))?;
    for generator in [
        "systemd-fstab-generator",
        "systemd-gpt-auto-generator",
        "systemd-hibernate-resume-generator",
    ] {
        symlink("/dev/null", root.join(GENERATORS).join(generator))?;
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [assets, root] = args.as_slice() else {
        eprintln!("Usage: prepare-fedora STAGED_FEDORA_ROOT");
        return ExitCode::from(2);
    };
    match prepare(Path::new(root), Path::new(assets)) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
