// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs;
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn path_output(process: &mut Command) -> Result<PathBuf> {
    let output = process.output()?;
    if !output.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            output.status
        )
        .into());
    }
    let path = output
        .stdout
        .strip_suffix(b"\n")
        .ok_or("Invalid path output")?;
    Ok(PathBuf::from(OsString::from_vec(path.to_vec())))
}

fn run(process: &mut Command) -> Result<()> {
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

fn stage(helpers: &Path, args: &[OsString]) -> Result<()> {
    let [source, generator, output, epoch, modules @ ..] = args else {
        return Err("Missing Fedora payload inputs".into());
    };
    let source = fs::canonicalize(source)?;
    let output = path_output(Command::new("realpath").args(["-m", "--"]).arg(output))?;
    if source == Path::new("/")
        || !source.is_dir()
        || output.starts_with(&source)
        || fs::symlink_metadata(&output).is_ok()
    {
        return Err("Unexpected Fedora payload source or output".into());
    }
    let mut pattern = output.clone().into_os_string();
    pattern.push(".fedora.XXXXXXXX");
    let work = Scratch(path_output(Command::new("mktemp").arg("-d").arg(pattern))?);
    run(Command::new("cp")
        .args(["-a", "--reflink=auto", "--"])
        .arg(source.join("."))
        .arg(&work.0))?;
    let executable = env::current_exe()?;
    run(Command::new(executable.with_file_name("prepare-fedora"))
        .arg(helpers)
        .arg(&work.0))?;
    if let [_, _, _, _, release, _, input, digest, commit] = modules {
        run(
            Command::new(executable.with_file_name("stage-rescue-runtime"))
                .arg(&work.0)
                .args([input, digest, release, commit]),
        )?;
    }
    if !modules.is_empty() {
        run(
            Command::new(executable.with_file_name("stage-boot-modules"))
                .arg("rescue")
                .arg(&work.0)
                .args(&modules[..modules.len().min(6)]),
        )?;
    }
    let packer = executable.with_file_name("make-initramfs-cpio");
    run(Command::new(packer)
        .arg(&work.0)
        .arg(generator)
        .arg(output)
        .arg(epoch))
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [helpers, args @ ..] = args.as_slice() else {
        return ExitCode::from(2);
    };
    if !(matches!(args.len(), 4 | 9)
        || (matches!(args.len(), 10 | 13) && args[9] == OsStr::new("--axion-rescue")))
    {
        eprintln!("Usage: build-fedora-payload STAGED_FEDORA_ROOT GEN_INIT_CPIO OUTPUT_GZIP EPOCH [KERNEL_TREE MODULE_ROOT INVENTORY CERTIFICATE RELEASE [--axion-rescue [INPUT_DIR INVENTORY_SHA256 KERNEL_SOURCE_COMMIT]]]");
        return ExitCode::from(2);
    }
    match stage(Path::new(helpers), args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
