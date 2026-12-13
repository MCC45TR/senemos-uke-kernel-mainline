// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::OsString;
use std::fs;
use std::io;
use std::os::fd::AsFd;
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const NAME: &str = "uke-coresight-cpu-737";
type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Temporary(PathBuf);

impl Drop for Temporary {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn run(command: &mut Command) -> Result<()> {
    let status = command.env("LC_ALL", "C").status()?;
    if !status.success() {
        return Err(format!(
            "{} failed: {status}",
            command.get_program().to_string_lossy()
        )
        .into());
    }
    Ok(())
}

fn package(root: &Path, epoch: &str, modes: &str) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let assets = root.join("kernel/patches/hwtracing").join(NAME);
    run(Command::new("sha256sum")
        .current_dir(&assets)
        .args(["--check", "--strict", "SHA256SUMS"])
        .stdout(io::stderr().as_fd().try_clone_to_owned()?))?;
    let result = Command::new("mktemp").arg("-d").output()?;
    if !result.status.success() {
        return Err("Could not create a CoreSight staging directory".into());
    }
    let work = Temporary(PathBuf::from(OsString::from_vec(
        result
            .stdout
            .strip_suffix(b"\n")
            .ok_or("Malformed staging directory")?
            .to_vec(),
    )));
    let copy = work.0.join(NAME);
    run(Command::new("cp").args(["-a", "--"]).arg(assets).arg(&copy))?;
    let members = ["configure-kernel-feature.rs", "interrupt.rs"];
    for member in members {
        fs::copy(root.join("tools/build").join(member), copy.join(member))?;
    }
    let checks = Command::new("sha256sum")
        .current_dir(&copy)
        .env("LC_ALL", "C")
        .args(members)
        .output()?;
    if !checks.status.success() {
        return Err("Could not checksum the CoreSight Rust sources".into());
    }
    use std::io::Write;
    fs::OpenOptions::new()
        .append(true)
        .open(copy.join("SHA256SUMS"))?
        .write_all(&checks.stdout)?;
    let mut tar = Command::new("tar")
        .env("LC_ALL", "C")
        .args([
            "--sort=name",
            &format!("--mtime=@{epoch}"),
            "--owner=0",
            "--group=0",
            "--numeric-owner",
            "--format=gnu",
            &format!("--mode={modes}"),
            "-C",
        ])
        .arg(&work.0)
        .args(["-cf", "-", NAME])
        .stdout(Stdio::piped())
        .spawn()?;
    let compressed = run(Command::new("xz")
        .args(["-T2", "-6"])
        .stdin(tar.stdout.take().ok_or("Missing tar output")?));
    let tar_status = tar.wait()?;
    compressed?;
    if !tar_status.success() {
        return Err("Could not package the complete CoreSight layer".into());
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let (root, epoch, modes) = match args.as_slice() {
        [root] => (root, "0", "u=rwX,go=rX"),
        [root, option, epoch] if option == "--published-epoch" => match epoch.to_str() {
            Some(epoch) if !epoch.is_empty() && epoch.bytes().all(|byte| byte.is_ascii_digit()) => {
                (root, epoch, "u=rwX,go=")
            }
            _ => return ExitCode::from(2),
        },
        _ => {
            eprintln!("Run without arguments or use --published-epoch SECONDS.");
            return ExitCode::from(2);
        }
    };
    match package(Path::new(root), epoch, modes) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
