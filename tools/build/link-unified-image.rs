// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::OsString;
use std::fmt;
use std::fs::{self, File};
use std::os::unix::ffi::OsStringExt;
use std::os::unix::process::ExitStatusExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, ExitStatus};

mod interrupt;

type Error = Box<dyn std::error::Error>;
type Result<T> = std::result::Result<T, Error>;
const BINDER_DEVICES: &str = "binder,hwbinder,vndbinder";

#[derive(Debug)]
struct CommandFailure {
    program: OsString,
    status: ExitStatus,
}

impl fmt::Display for CommandFailure {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            formatter,
            "{} failed: {}",
            self.program.to_string_lossy(),
            self.status
        )
    }
}

impl std::error::Error for CommandFailure {}

fn output(process: &mut Command) -> Result<Vec<u8>> {
    let result = process.env("LC_ALL", "C").output()?;
    if !result.status.success() {
        return Err(CommandFailure {
            program: process.get_program().into(),
            status: result.status,
        }
        .into());
    }
    Ok(result.stdout)
}

fn run(process: &mut Command) -> Result<()> {
    if interrupt::received().is_some() {
        return Err("Unified link interrupted".into());
    }
    let status = process.env("LC_ALL", "C").status()?;
    if !status.success() {
        return Err(CommandFailure {
            program: process.get_program().into(),
            status,
        }
        .into());
    }
    if interrupt::received().is_some() {
        return Err("Unified link interrupted".into());
    }
    Ok(())
}

fn digest(path: &Path) -> Result<Vec<u8>> {
    let bytes = output(Command::new("sha256sum").stdin(File::open(path)?))?;
    let digest = bytes.get(..64).ok_or("SHA-256 output is short")?;
    if !digest.iter().all(u8::is_ascii_hexdigit) {
        return Err("Invalid SHA-256 output".into());
    }
    Ok(digest.to_vec())
}

fn release_parts(release: &str) -> Option<&str> {
    let (version, local) = release.split_once('-')?;
    let fields: Vec<_> = version.split('.').collect();
    let revision = local.strip_suffix("-unstable")?;
    if fields.len() != 3
        || fields
            .iter()
            .any(|field| field.is_empty() || !field.bytes().all(|byte| byte.is_ascii_digit()))
        || revision.is_empty()
        || revision.starts_with('0')
        || !revision.bytes().all(|byte| byte.is_ascii_digit())
    {
        return None;
    }
    Some(local)
}

fn option_arg(prefix: &str, value: &Path) -> OsString {
    let mut option = OsString::from(prefix);
    option.push(value);
    option
}

fn kconfig(tree: &Path, path: &Path, field: &str, value: &OsString) -> Result<()> {
    run(Command::new("bash")
        .arg(tree.join("scripts/config"))
        .arg("--file")
        .arg(path)
        .args(["--set-str", field])
        .arg(value))
}

fn unaffected(config: &str) -> impl Iterator<Item = &str> {
    config.split_terminator('\n').filter(|line| {
        ![
            "CONFIG_ANDROID_BINDER_DEVICES=",
            "CONFIG_CMDLINE=",
            "CONFIG_INITRAMFS_SOURCE=",
        ]
        .iter()
        .any(|prefix| line.starts_with(prefix))
    })
}

fn link(tree: &Path, build: &Path, compose: &Path, jobs: &str) -> Result<()> {
    let tree = fs::canonicalize(tree)?;
    let build = fs::canonicalize(build)?;
    let compose = fs::canonicalize(compose)?;
    if jobs.is_empty() || jobs.starts_with('0') || !jobs.bytes().all(|byte| byte.is_ascii_digit()) {
        return Err("Invalid job count".into());
    }
    let ramdisk = compose.join("unified-initramfs.cpio.gz");
    let config = build.join(".config");
    let key = build.join("certs/signing_key.x509");
    if !ramdisk.is_file() || !key.is_file() || !build.join("certs/signing_key.pem").is_file() {
        return Err("Missing ramdisk or signing inputs".into());
    }
    let original = fs::read_to_string(&config)?;
    for required in [
        "CONFIG_MODULE_SIG_FORCE=y",
        "CONFIG_ANDROID_BINDER_IPC=y",
        "CONFIG_ANDROID_BINDERFS=y",
    ] {
        if !original.split_terminator('\n').any(|line| line == required) {
            return Err(format!("Missing {required}").into());
        }
    }
    let release = fs::read_to_string(build.join("include/config/kernel.release"))?;
    let release = release.trim_end_matches('\n');
    let local = release_parts(release).ok_or("Unexpected kernel ABI")?;
    let expected = output(Command::new("jq").args([
        "-er", "--arg", "release", release,
        r#"select(.schema_version == 1 and .architecture == "aarch64" and .release_id == $release)
        | .initramfs_sha256 | select(test("^[0-9a-f]{64}$"))"#,
    ]).arg(compose.join("unified-boot-manifest.json")))?;
    if digest(&ramdisk)? != expected.strip_suffix(b"\n").unwrap_or(&expected) {
        return Err("Unified ramdisk digest mismatch".into());
    }
    let key_digest = digest(&key)?;
    let backup = output(
        Command::new("mktemp")
            .arg("-d")
            .arg(build.join(".uke-unified-link.XXXXXXXX")),
    )?;
    let backup = PathBuf::from(OsString::from_vec(
        backup
            .strip_suffix(b"\n")
            .ok_or("Invalid backup directory")?
            .to_vec(),
    ));
    let saved = backup.join("legacy.config");
    if let Err(error) = fs::copy(&config, &saved) {
        fs::remove_dir_all(backup)?;
        return Err(error.into());
    }
    let result: Result<()> = (|| {
        let command_line_helper = env::current_exe()?.with_file_name("set-unified-kernel-cmdline");
        run(Command::new(command_line_helper).arg(&tree).arg(&config))?;
        kconfig(
            &tree,
            &config,
            "INITRAMFS_SOURCE",
            &ramdisk.clone().into_os_string(),
        )?;
        kconfig(
            &tree,
            &config,
            "ANDROID_BINDER_DEVICES",
            &BINDER_DEVICES.into(),
        )?;
        let make = || {
            let mut process = Command::new("make");
            process
                .arg("-C")
                .arg(&tree)
                .arg(option_arg("O=", &build))
                .args(["ARCH=arm64", "LLVM=1", &format!("LOCALVERSION=-{local}")]);
            process
        };
        run(make().arg("olddefconfig"))?;
        let updated = fs::read_to_string(&config)?;
        if !unaffected(&original).eq(unaffected(&updated)) {
            return Err("The resolved configuration changed outside the unified options".into());
        }
        let source = format!("CONFIG_INITRAMFS_SOURCE=\"{}\"", ramdisk.display());
        let binder = format!("CONFIG_ANDROID_BINDER_DEVICES=\"{BINDER_DEVICES}\"");
        for required in [source, binder] {
            if !updated.split_terminator('\n').any(|line| line == required) {
                return Err(format!("The resolved config did not preserve {required}").into());
            }
        }
        let resolved = output(make().arg("-s").arg("kernelrelease"))?;
        if resolved.strip_suffix(b"\n").unwrap_or(&resolved) != release.as_bytes() {
            return Err("The linked configuration changed the kernel ABI".into());
        }
        run(make().arg(format!("-j{jobs}")).arg("Image"))?;
        if digest(&key)? != key_digest {
            return Err("The module signing certificate changed while linking".into());
        }
        Ok(())
    })();
    if let Err(error) = &result {
        if fs::copy(&saved, &config).is_err() {
            eprintln!("{error}");
            eprintln!(
                "The original link configuration is retained at {}",
                saved.display()
            );
            std::process::exit(44);
        }
    }
    fs::remove_dir_all(backup)?;
    result
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [tree, build, compose, jobs] = args.as_slice() else {
        eprintln!(
            "Usage: link-unified-image PREPARED_LINUX_TREE BUILD_OUTPUT COMPOSED_INITRAMFS JOBS"
        );
        return ExitCode::from(2);
    };
    match interrupt::install()
        .map_err(Error::from)
        .and_then(|()| jobs.to_str().ok_or_else(|| "Invalid job count".into()))
        .and_then(|jobs| link(Path::new(tree), Path::new(build), Path::new(compose), jobs))
    {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            let status = error
                .downcast_ref::<CommandFailure>()
                .map(|error| error.status);
            let code = interrupt::received()
                .or_else(|| status.and_then(|status| status.signal()))
                .map(|signal| 128 + signal)
                .or_else(|| status.and_then(|status| status.code()))
                .unwrap_or(1);
            ExitCode::from(code as u8)
        }
    }
}
