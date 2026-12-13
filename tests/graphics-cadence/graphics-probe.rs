// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::OsStr;
use std::os::unix::process::ExitStatusExt;
use std::process::{Command, ExitCode, ExitStatus, Stdio};

fn code(status: ExitStatus) -> u8 {
    status
        .code()
        .or_else(|| status.signal().map(|signal| 128 + signal))
        .unwrap_or(1) as u8
}

fn run_probe() -> Result<(), u8> {
    let result = Command::new("busctl")
        .args([
            "--system",
            "get-property",
            "org.freedesktop.UPower.PowerProfiles",
            "/org/freedesktop/UPower/PowerProfiles",
            "org.freedesktop.UPower.PowerProfiles",
            "ActiveProfile",
        ])
        .stderr(Stdio::inherit())
        .output()
        .map_err(|error| {
            eprintln!("{error}");
            127
        })?;
    if !result.status.success() {
        return Err(code(result.status));
    }
    let value = String::from_utf8_lossy(&result.stdout);
    let profile = match value.trim_end_matches('\n') {
        r#"s "power-saver""# => "power-saver",
        r#"s "balanced""# => "balanced",
        r#"s "performance""# => "performance",
        _ => {
            eprintln!("PowerProfiles returned an unknown active profile");
            return Err(65);
        }
    };
    println!("{profile}");
    Ok(())
}

fn ksvg(path: &OsStr) -> Result<(), u8> {
    let dynamic = Command::new("readelf")
        .args(["--wide", "--dynamic", "--"])
        .arg(path)
        .env("LC_ALL", "C")
        .stderr(Stdio::inherit())
        .output()
        .map_err(|error| {
            eprintln!("{error}");
            127
        })?;
    if !dynamic.status.success() {
        return Err(code(dynamic.status));
    }
    if !String::from_utf8_lossy(&dynamic.stdout)
        .lines()
        .any(|line| {
            line.split_once("(SONAME)")
                .is_some_and(|(_, soname)| soname.contains("[libKF6Svg.so.6]"))
        })
    {
        eprintln!("Expected a KSvg 6 shared library");
        return Err(65);
    }
    let mut symbols = Command::new("readelf")
        .args(["--wide", "--dyn-syms", "--"])
        .arg(path)
        .env("LC_ALL", "C")
        .stdout(Stdio::piped())
        .spawn()
        .map_err(|error| {
            eprintln!("{error}");
            127
        })?;
    let demangled = Command::new("c++filt")
        .env("LC_ALL", "C")
        .stdin(symbols.stdout.take().expect("readelf output is piped"))
        .stderr(Stdio::inherit())
        .output();
    let status = symbols.wait().map_err(|_| 1)?;
    let demangled = demangled.map_err(|_| 127)?;
    if !demangled.status.success() {
        return Err(code(demangled.status));
    }
    if !status.success() {
        return Err(code(status));
    }
    let (mut png, mut insert, mut shared, mut pixmap_find, mut pixmap_insert) =
        (false, false, false, false, false);
    for line in String::from_utf8_lossy(&demangled.stdout).lines() {
        let mut fields = line.split_ascii_whitespace();
        if fields.nth(6) != Some("UND") {
            continue;
        }
        if let Some(symbol) = fields.next() {
            png |= symbol.starts_with("KLocalImageCacheImplementation::serializeImage(");
            insert |= symbol.starts_with("KSharedDataCache::insert(");
            shared |= symbol.starts_with("KSharedDataCache::")
                || symbol.starts_with("KLocalImageCacheImplementation::");
            pixmap_find |= symbol.starts_with("QPixmapCache::find(");
            pixmap_insert |= symbol.starts_with("QPixmapCache::insert(");
        }
    }
    if png && insert && !pixmap_find && !pixmap_insert {
        println!("shared-png");
    } else if !shared && pixmap_find && pixmap_insert {
        println!("process-pixmap");
    } else {
        eprintln!("Unclassified KSvg cache imports");
        return Err(65);
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let result = match args.as_slice() {
        [mode] if mode == "power-profile" => run_probe(),
        [mode, path] if mode == "ksvg-cache" => ksvg(path),
        _ => {
            eprintln!("Usage: graphics-probe power-profile | ksvg-cache LIBKF6SVG_ELF");
            Err(64)
        }
    };
    ExitCode::from(result.err().unwrap_or(0))
}
