// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::OsStr;
use std::process::{Command, ExitCode};

fn component(value: &str) -> Option<u32> {
    if value.is_empty()
        || value.len() > 9
        || !value.bytes().all(|byte| byte.is_ascii_digit())
        || (value.len() > 1 && value.starts_with('0'))
    {
        return None;
    }
    value.parse().ok()
}

fn version(value: &str) -> Option<[u32; 3]> {
    let mut fields = value.split('.');
    let major = component(fields.next()?)?;
    let minor = component(fields.next()?)?;
    let patch = component(fields.next()?)?;
    (major > 0 && fields.next().is_none()).then_some([major, minor, patch])
}

fn revision(value: &str) -> Option<u32> {
    let revision = match value.split_once(".fc") {
        Some((revision, fedora))
            if !fedora.is_empty() && fedora.bytes().all(|b| b.is_ascii_digit()) =>
        {
            revision
        }
        Some(_) => return None,
        None => value,
    };
    component(revision).filter(|revision| *revision > 0)
}

fn upstream_version(makefile: &str) -> Option<[u32; 3]> {
    let mut values = [None; 4];
    for line in makefile.lines() {
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let index = match key.trim() {
            "VERSION" => 0,
            "PATCHLEVEL" => 1,
            "SUBLEVEL" => 2,
            "EXTRAVERSION" => 3,
            _ => continue,
        };
        if values[index].replace(value.trim()).is_some() {
            return None;
        }
    }
    match values {
        [Some(major), Some(minor), Some(patch), Some("")] => {
            version(&format!("{major}.{minor}.{patch}"))
        }
        _ => None,
    }
}

fn calculate(
    archive: &OsStr,
    previous_version: &OsStr,
    previous_revision: &OsStr,
) -> Result<(String, u32), (u8, String)> {
    let previous = previous_version
        .to_str()
        .and_then(version)
        .ok_or_else(|| (1, "Invalid previous RPM version.".into()))?;
    let previous_revision = previous_revision
        .to_str()
        .and_then(revision)
        .ok_or_else(|| (1, "Invalid previous RPM release.".into()))?;
    let makefile = Command::new("tar")
        .args([
            "--extract",
            "--xz",
            "--to-stdout",
            "--wildcards",
            "--no-wildcards-match-slash",
            "--file",
        ])
        .arg(archive)
        .arg("linux-*/Makefile")
        .env("LC_ALL", "C")
        .output()
        .map_err(|error| (1, error.to_string()))?;
    if !makefile.status.success() {
        return Err((
            1,
            String::from_utf8_lossy(&makefile.stderr).trim_end().into(),
        ));
    }
    let source = std::str::from_utf8(&makefile.stdout)
        .ok()
        .and_then(upstream_version)
        .ok_or_else(|| (1, "Invalid Linux version in the source archive.".into()))?;
    let [major, minor, patch] = source;
    let display = format!("{major}.{minor}.{patch}");
    // Each component is canonical unsigned decimal, so tuple order agrees
    // with RPM version order for every version accepted by this tool.
    use std::cmp::Ordering;
    match source.cmp(&previous) {
        Ordering::Greater => Ok((display, 1)),
        Ordering::Equal if previous_revision < 999_999_999 => Ok((display, previous_revision + 1)),
        Ordering::Equal => Err((1, "RPM revision exceeds the supported range.".into())),
        Ordering::Less => Err((
            2,
            format!(
                "Linux {display} precedes the published {}.",
                previous_version.to_string_lossy()
            ),
        )),
    }
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [archive, previous_version, previous_revision] = args.as_slice() else {
        eprintln!(
            "Usage: normal-kernel-release LINUX_ARCHIVE PREVIOUS_RPM_VERSION PREVIOUS_RPM_RELEASE"
        );
        return ExitCode::from(2);
    };
    match calculate(archive, previous_version, previous_revision) {
        Ok((version, revision)) => {
            println!("{version}\t{revision}\t{version}-{revision}");
            ExitCode::SUCCESS
        }
        Err((code, message)) => {
            eprintln!("{message}");
            ExitCode::from(code)
        }
    }
}
