// SPDX-License-Identifier: GPL-2.0-only
use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::io::{self, Write};
use std::os::unix::ffi::OsStringExt;
use std::os::unix::fs::PermissionsExt;
use std::os::unix::process::ExitStatusExt;
use std::path::{Component, Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

#[path = "../build/interrupt.rs"]
mod interrupt;

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn command(program: impl AsRef<OsStr>, tree: &Path) -> Command {
    let mut command = Command::new(program);
    command.current_dir(tree).env("LC_ALL", "C");
    command
}

fn checked(command: &mut Command) -> Result<()> {
    let status = command.status()?;
    if status.success() {
        Ok(())
    } else {
        Err(format!(
            "{} failed: {status}",
            command.get_program().to_string_lossy()
        )
        .into())
    }
}

fn scratch(tree: &Path, output: &Path) -> Result<PathBuf> {
    let result = command("mktemp", tree)
        .arg("-d")
        .arg(output.join("source-rebase.XXXXXXXX"))
        .output()?;
    if !result.status.success() {
        return Err("Could not create the source rebase directory".into());
    }
    let path = result
        .stdout
        .strip_suffix(b"\n")
        .ok_or("Invalid mktemp output")?;
    Ok(PathBuf::from(OsString::from_vec(path.to_vec())))
}

fn valid_path(value: &str) -> bool {
    !value.is_empty()
        && !value.starts_with('/')
        && value
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || b"_./,+@-".contains(&byte))
        && !Path::new(value)
            .components()
            .any(|part| part == Component::ParentDir)
}

fn file(path: &Path) -> Result<Option<fs::Metadata>> {
    match fs::symlink_metadata(path) {
        Ok(info) if info.is_file() => Ok(Some(info)),
        Ok(_) => Err(format!("Invalid rebase input {}", path.display()).into()),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(None),
        Err(error) => Err(error.into()),
    }
}

fn matches(first: &Path, second: &Path, tree: &Path) -> Result<bool> {
    match (file(first)?, file(second)?) {
        (None, None) => Ok(true),
        (Some(a), Some(b)) if a.permissions().mode() == b.permissions().mode() => {
            Ok(command("cmp", tree)
                .args(["-s", "--"])
                .arg(first)
                .arg(second)
                .status()?
                .success())
        }
        _ => Ok(false),
    }
}

fn copy(source: &Path, target: &Path, tree: &Path) -> Result<()> {
    checked(
        command("cp", tree)
            .args(["-p", "--"])
            .arg(source)
            .arg(target),
    )
}

fn checksum(tree: &Path, digest: &str, path: &str) -> Result<bool> {
    let mut process = command("sha256sum", tree)
        .args(["--check", "--strict", "--quiet", "-"])
        .stdin(Stdio::piped())
        .spawn()?;
    let mut input = process
        .stdin
        .take()
        .ok_or("Could not open checksum input")?;
    let sent = writeln!(input, "{digest}  {path}");
    drop(input);
    let status = process.wait()?;
    sent?;
    Ok(status.success())
}

struct Rebase<'a> {
    tree: &'a Path,
    assets: &'a Path,
    work: &'a Path,
    changed: Vec<PathBuf>,
    created: Vec<PathBuf>,
}

impl Rebase<'_> {
    fn plan(&self, receipt: &Path, only_arm64: bool) -> Result<Vec<PathBuf>> {
        let mut resolved = BTreeMap::new();
        let resolutions = self.assets.join("resolved-preimages.sha256");
        if !only_arm64 && resolutions.is_file() {
            for line in fs::read_to_string(resolutions)?.lines() {
                let fields: Vec<_> = line.split_ascii_whitespace().collect();
                let [digest, path] = fields.as_slice() else {
                    return Err("Malformed resolved preimage".into());
                };
                if digest.len() != 64
                    || !digest
                        .bytes()
                        .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
                    || !valid_path(path)
                    || file(&self.assets.join("resolved").join(path))?.is_none()
                {
                    return Err("Invalid resolved preimage".into());
                }
                resolved.insert((*path).to_string(), (*digest).to_string());
            }
        }
        let upstream = if only_arm64 {
            "arch/arm64/Kconfig\n".into()
        } else {
            fs::read_to_string(self.assets.join("upstream-paths"))?
        };
        let paths: BTreeSet<_> = upstream
            .lines()
            .filter(|line| !line.trim().is_empty())
            .chain(resolved.keys().map(String::as_str))
            .collect();
        let mut receipt = File::create(receipt)?;
        let mut counts = BTreeMap::<&str, usize>::new();
        let mut changes = Vec::new();
        let mut conflicts = Vec::new();
        for name in paths {
            if interrupt::received().is_some() {
                return Err("Source rebase interrupted".into());
            }
            if !valid_path(name) {
                return Err(format!("Invalid rebase path: {name}").into());
            }
            let path = Path::new(name);
            let current = self.tree.join(path);
            let old = self.assets.join("old").join(path);
            let new = self.assets.join("new").join(path);
            let staged = self.work.join("next").join(path);
            let current_mode = file(&current)?;
            let old_mode = file(&old)?;
            let new_mode = file(&new)?;
            let state = if let Some(digest) = resolved.get(name) {
                let chosen = self.assets.join("resolved").join(path);
                if !checksum(self.tree, digest, name)? {
                    "conflict"
                } else if matches(&current, &chosen, self.tree)? {
                    "resolved"
                } else {
                    fs::create_dir_all(staged.parent().ok_or("Missing staging directory")?)?;
                    copy(&chosen, &staged, self.tree)?;
                    changes.push(path.into());
                    "resolved"
                }
            } else {
                if old_mode.is_none() && new_mode.is_none() {
                    return Err(format!("Missing upstream input: {name}").into());
                }
                if matches(&current, &new, self.tree)? {
                    "already-applied"
                } else {
                    fs::create_dir_all(staged.parent().ok_or("Missing staging directory")?)?;
                    if matches(&current, &old, self.tree)? {
                        if new_mode.is_some() {
                            copy(&new, &staged, self.tree)?;
                        }
                        changes.push(path.into());
                        "upstream"
                    } else if let (Some(current_mode), Some(old_mode), Some(new_mode)) =
                        (current_mode, old_mode, new_mode)
                    {
                        if old_mode.permissions().mode() == new_mode.permissions().mode()
                            && command("git", self.tree)
                                .args(["merge-file", "-p", "--"])
                                .arg(&current)
                                .arg(&old)
                                .arg(&new)
                                .stdout(File::create(&staged)?)
                                .status()?
                                .success()
                        {
                            fs::set_permissions(&staged, current_mode.permissions())?;
                            changes.push(path.into());
                            "merged"
                        } else {
                            "conflict"
                        }
                    } else {
                        "conflict"
                    }
                }
            };
            writeln!(receipt, "{state}\t{name}")?;
            *counts.entry(state).or_default() += 1;
            if state == "conflict" {
                conflicts.push(name);
            }
        }
        for (state, count) in counts {
            println!("{state} {count}");
        }
        if !conflicts.is_empty() {
            for path in conflicts {
                eprintln!("{path}");
            }
            return Err("Source rebase has conflicts".into());
        }
        Ok(changes)
    }

    fn apply(&mut self, paths: Vec<PathBuf>) -> Result<()> {
        for path in paths {
            if interrupt::received().is_some() {
                return Err("Source rebase interrupted".into());
            }
            let target = self.tree.join(&path);
            let original = self.work.join("original").join(&path);
            let staged = self.work.join("next").join(&path);
            if target.is_file() {
                fs::create_dir_all(original.parent().ok_or("Missing backup directory")?)?;
                copy(&target, &original, self.tree)?;
            }
            self.changed.push(path);
            if staged.is_file() {
                let mut missing = Vec::new();
                for parent in target.ancestors().skip(1) {
                    if parent.is_dir() {
                        break;
                    }
                    missing.push(parent.to_path_buf());
                }
                for directory in missing.into_iter().rev() {
                    fs::create_dir(&directory)?;
                    self.created.push(directory);
                }
                copy(&staged, &target, self.tree)?;
            } else {
                fs::remove_file(&target)?;
            }
            if !matches(&target, &staged, self.tree)? {
                return Err("Rebased file differs from the staged copy".into());
            }
        }
        Ok(())
    }

    fn restore(&self) -> bool {
        let mut ok = true;
        for path in &self.changed {
            let target = self.tree.join(path);
            let original = self.work.join("original").join(path);
            if original.is_file() {
                ok &= copy(&original, &target, self.tree).is_ok()
                    && matches(&target, &original, self.tree).unwrap_or(false);
            } else {
                match fs::symlink_metadata(&target) {
                    Ok(info) if info.is_file() || info.file_type().is_symlink() => {
                        ok &= fs::remove_file(&target).is_ok()
                    }
                    Err(error) if error.kind() == io::ErrorKind::NotFound => {}
                    _ => ok = false,
                }
            }
        }
        for directory in self.created.iter().rev() {
            ok &= fs::remove_dir(directory).is_ok();
        }
        ok
    }
}

fn run(args: &[OsString]) -> Result<u8> {
    let [tree, assets, receipt, args @ ..] = args else {
        return Err("Missing source rebase paths".into());
    };
    let (only_arm64, args) = match args {
        [option, args @ ..] if option == "--arm64-kconfig-only" => (true, args),
        _ => (false, args),
    };
    let [program, arguments @ ..] = args else {
        return Err("Missing command to wrap".into());
    };
    let tree = fs::canonicalize(tree)?;
    let assets = fs::canonicalize(assets)?;
    if !tree.join("Makefile").is_file() {
        return Err("Missing Linux source Makefile".into());
    }
    checked(command("sha256sum", &assets).args(["--check", "--strict", "--quiet", "SHA256SUMS"]))?;
    let output = Command::new("realpath")
        .args(["-m", "--"])
        .arg(receipt)
        .output()?;
    if !output.status.success() {
        return Err("Invalid source rebase receipt path".into());
    }
    let receipt = PathBuf::from(OsString::from_vec(
        output
            .stdout
            .strip_suffix(b"\n")
            .ok_or("Invalid receipt path")?
            .to_vec(),
    ));
    let directory = receipt.parent().ok_or("Missing receipt directory")?;
    fs::create_dir_all(directory)?;
    let work = scratch(&tree, directory)?;
    let mut rebase = Rebase {
        tree: &tree,
        assets: &assets,
        work: &work,
        changed: Vec::new(),
        created: Vec::new(),
    };
    let result = (|| -> Result<u8> {
        let paths = rebase.plan(&receipt, only_arm64)?;
        rebase.apply(paths)?;
        if let Some(signal) = interrupt::received() {
            return Ok((128 + signal) as u8);
        }
        let status = match command(program, &tree).args(arguments).status() {
            Ok(status) => status
                .code()
                .or_else(|| status.signal().map(|signal| 128 + signal))
                .unwrap_or(1),
            Err(error) if error.kind() == io::ErrorKind::NotFound => 127,
            Err(error) if error.kind() == io::ErrorKind::PermissionDenied => 126,
            Err(error) => return Err(error.into()),
        };
        Ok(status as u8)
    })();
    if !rebase.restore() || matches!(result, Ok(44)) {
        eprintln!("Source restoration needs examination in {}", work.display());
        return Ok(44);
    }
    fs::remove_dir_all(work)?;
    if let Some(signal) = interrupt::received() {
        return Ok((128 + signal) as u8);
    }
    result
}

fn main() -> ExitCode {
    let result = interrupt::install()
        .map_err(Into::into)
        .and_then(|()| run(&env::args_os().skip(1).collect::<Vec<_>>()));
    match result {
        Ok(code) => ExitCode::from(code),
        Err(error) => {
            eprintln!("{error}");
            interrupt::received().map_or(ExitCode::FAILURE, |signal| {
                ExitCode::from((128 + signal) as u8)
            })
        }
    }
}
