// SPDX-License-Identifier: GPL-2.0-only
use std::collections::HashSet;
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs;
use std::io::{self, Write};
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Scratch(PathBuf);

impl Scratch {
    fn create() -> Result<Self> {
        let output = Command::new("mktemp").arg("-d").output()?;
        if !output.status.success() {
            return Err("Could not create a temporary source inspection directory".into());
        }
        let path = output
            .stdout
            .strip_suffix(b"\n")
            .ok_or("Malformed mktemp output")?;
        Ok(Self(PathBuf::from(OsString::from_vec(path.to_vec()))))
    }
}

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn command(program: &str, directory: &Path) -> Command {
    let mut child = Command::new(program);
    child.current_dir(directory).env("LC_ALL", "C");
    child
}

fn run(child: &mut Command) -> Result<()> {
    let status = child.status()?;
    if !status.success() {
        return Err(format!("{} failed: {status}", child.get_program().to_string_lossy()).into());
    }
    Ok(())
}

fn validate_layers(path: &Path) -> Result<()> {
    if path.join("SHA256SUMS").is_file() || path.join("build-with-layer.sh").is_file() {
        run(command("sha256sum", path).args(["--check", "--strict", "--quiet", "SHA256SUMS"]))?;
    }
    let mut entries = fs::read_dir(path)?.collect::<io::Result<Vec<_>>>()?;
    entries.sort_by_key(|entry| entry.file_name());
    for entry in entries {
        if entry.file_type()?.is_dir() {
            validate_layers(&entry.path())?;
        } else if entry.file_name() == "build-with-layer.sh" {
            let source = fs::read(entry.path())?;
            let shell = if source.starts_with(b"#!/bin/sh\n") {
                "sh"
            } else {
                "bash"
            };
            run(command(shell, path).args(["-n", "build-with-layer.sh"]))?;
        }
    }
    Ok(())
}

struct FileRecord<'a> {
    path: &'a str,
    digest: &'a str,
    source: &'a str,
    member: &'a str,
}

fn records(layout: &str) -> Result<Vec<FileRecord<'_>>> {
    let mut previous = "";
    let mut records = Vec::new();
    for line in layout.lines() {
        let mut fields = line.splitn(4, '\t');
        let path = fields.next().ok_or("Missing source path")?;
        let digest = fields.next().ok_or("Missing source digest")?;
        let source = fields.next().ok_or("Missing source reference")?;
        let member = fields.next().ok_or("Missing source archive member")?;
        if path <= previous
            || source.is_empty()
            || member.is_empty()
            || digest.len() != 64
            || !digest
                .bytes()
                .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
        {
            return Err(format!("Invalid or unsorted source layout entry: {path}").into());
        }
        records.push(FileRecord {
            path,
            digest,
            source,
            member,
        });
        previous = path;
    }
    if records.is_empty() {
        return Err("Empty kernel source layout".into());
    }
    Ok(records)
}

fn validate_files(root: &Path, files: &[FileRecord<'_>]) -> Result<()> {
    let mut child = command("sha256sum", root)
        .args(["--check", "--strict", "--quiet", "-"])
        .stdin(Stdio::piped())
        .spawn()?;
    let mut input = child.stdin.take().ok_or("Could not open checksum input")?;
    let sent = files
        .iter()
        .try_for_each(|file| writeln!(input, "{}  {}", file.digest, file.path));
    drop(input);
    let status = child.wait()?;
    sent?;
    if !status.success() {
        return Err("Source layout checksums failed".into());
    }
    Ok(())
}

fn compare_sources(
    root: &Path,
    inputs: &Path,
    source_dir: Option<&Path>,
    work: &Path,
    files: &[FileRecord<'_>],
) -> Result<()> {
    let mut extracted = HashSet::new();
    for file in files {
        let original = source_dir.unwrap_or(inputs).join(file.source);
        if source_dir.is_none() && !original.is_file() {
            continue;
        }
        let upstream = if file.member == "-" {
            original
        } else {
            let unpacked = work.join(file.source);
            if extracted.insert(file.source) {
                fs::create_dir(&unpacked)?;
                run(command("tar", root)
                    .arg("-xJf")
                    .arg(&original)
                    .arg("-C")
                    .arg(&unpacked))?;
            }
            unpacked.join(file.member)
        };
        run(command("cmp", root).arg("--").arg(file.path).arg(upstream))?;
    }
    Ok(())
}

fn patch_names(root: &Path, series: &str) -> Result<String> {
    let mut list = String::new();
    for patch in fs::read_to_string(root.join(series))?.lines() {
        if !root.join("kernel/patches").join(patch).is_file() {
            return Err(format!("Missing patch in {series}: {patch}").into());
        }
        list.push_str(patch.rsplit('/').next().unwrap_or(patch));
        list.push('\n');
    }
    Ok(list)
}

fn validate_series(root: &Path, source_dir: Option<&Path>, work: &Path) -> Result<()> {
    let baseline = patch_names(root, "kernel/patches/series")?;
    let lock = command("jq", root)
        .args([
            "-r",
            ".patches[].path | split(\"/\") | last",
            "kernel/source-lock.json",
        ])
        .output()?;
    if !lock.status.success() || baseline.as_bytes() != lock.stdout {
        return Err("The base patch series disagrees with the source lock".into());
    }
    if source_dir.is_some()
        && baseline.as_bytes()
            != fs::read(
                work.join("senemos-uke-adaptation-7.3.5.tar.xz/senemos-adaptation/patches/series"),
            )?
    {
        return Err("The base patch series disagrees with the adaptation archive".into());
    }
    let spec = fs::read_to_string(
        root.join("packaging/rpm/kernel/senemos-uke-linux-kernel-mainline.spec"),
    )?;
    let delta = patch_names(root, "kernel/patches/release-delta.series")?;
    let mut recipe = String::new();
    for line in spec.lines() {
        let Some((name, member)) = line.split_once('=') else {
            continue;
        };
        if matches!(
            name,
            "dpu_gamma_patch"
                | "o82_preferred_patch"
                | "fixed_dsi_patch"
                | "rtc_bindings_patch"
                | "rtc_counter_patch"
        ) {
            if !member.starts_with('$') {
                continue;
            }
            if let Some((_, file)) = member.split_once('/') {
                if file.ends_with(".patch") && !file.bytes().any(|byte| byte.is_ascii_whitespace())
                {
                    recipe.push_str(file);
                    recipe.push('\n');
                }
            }
        }
    }
    if recipe != delta {
        return Err("The normal RPM recipe disagrees with the release patch series".into());
    }
    Ok(())
}

fn check(root: &Path, source: Option<&OsStr>) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let inputs = root.join("packaging/rpm/kernel/inputs");
    let source = source
        .filter(|path| !path.is_empty())
        .map(|path| root.join(path));
    let work = Scratch::create()?;
    run(command("sha256sum", &inputs).args(["--check", "--strict", "--quiet", "SHA256SUMS"]))?;
    validate_layers(&root.join("kernel/patches"))?;
    let layout = fs::read_to_string(root.join("kernel/source-layout.tsv"))?;
    let files = records(&layout)?;
    validate_files(&root, &files)?;
    compare_sources(&root, &inputs, source.as_deref(), &work.0, &files)?;
    validate_series(&root, source.as_deref(), &work.0)
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let (root, source) = match args.as_slice() {
        [root] => (root, None),
        [root, source] => (root, Some(source.as_os_str())),
        _ => return ExitCode::FAILURE,
    };
    match check(Path::new(root), source) {
        Ok(()) => {
            println!("Kernel source layout checks passed.");
            ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
