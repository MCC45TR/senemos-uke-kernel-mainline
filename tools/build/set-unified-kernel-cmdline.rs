// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::OsString;
use std::fs;
use std::path::Path;
use std::process::{Command, ExitCode};

const REQUIRED: [&str; 4] = [
    "CONFIG_CMDLINE_FORCE=y",
    "CONFIG_BOOT_CONFIG=y",
    "CONFIG_BOOT_CONFIG_FORCE=y",
    "CONFIG_INITRAMFS_FORCE=y",
];

fn project(config: &str) -> Result<String, String> {
    for option in REQUIRED {
        if !config.lines().any(|line| line == option) {
            return Err(format!("Missing {option}"));
        }
    }
    let mut command_lines = config
        .lines()
        .filter(|line| line.starts_with("CONFIG_CMDLINE="));
    let old = command_lines
        .next()
        .and_then(|line| line.strip_prefix("CONFIG_CMDLINE=\""))
        .and_then(|line| line.strip_suffix('"'))
        .ok_or("Expected a quoted CONFIG_CMDLINE")?;
    if command_lines.next().is_some()
        || old.is_empty()
        || !old
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || b"_,./:= -".contains(&byte))
    {
        return Err("Invalid or repeated CONFIG_CMDLINE".into());
    }
    let mut neutral = vec!["rdinit=/init", "senemos.boot=unified-v1"];
    let mut init = 0;
    let mut root = 0;
    let discard = [
        "rootfstype=",
        "rootflags=",
        "rootwait=",
        "rootdelay=",
        "rd.",
        "systemd.",
        "plymouth.",
    ];
    let conflicting = [
        "root=",
        "rdinit=",
        "androidboot.",
        "senemos.boot=",
        "senemos.root=",
        "senemos.super=",
        "senemos.role=",
        "resume=",
        "resume_offset=",
    ];
    for argument in old.split_ascii_whitespace() {
        match argument {
            "rdinit=/usr/lib/systemd/systemd" => init += 1,
            "root=PARTLABEL=linux" => root += 1,
            "ro" | "rw" | "rootwait" | "splash" => {}
            _ if discard.iter().any(|prefix| argument.starts_with(prefix)) => {}
            _ if conflicting
                .iter()
                .any(|prefix| argument.starts_with(prefix)) =>
            {
                return Err(format!("Refusing conflicting kernel argument {argument}"));
            }
            _ => neutral.push(argument),
        }
    }
    if init != 1 || root != 1 {
        return Err("Expected exactly one Fedora rdinit and Linux root selector".into());
    }
    Ok(neutral.join(" "))
}

fn run(tree: &Path, config: &Path) -> Result<(), Box<dyn std::error::Error>> {
    let tree = fs::canonicalize(tree)?;
    let config = fs::canonicalize(config)?;
    if !tree
        .join("arch/arm64/kernel/uke-unified-bootargs.h")
        .is_file()
    {
        return Err("Missing unified bootargs layer".into());
    }
    let command_line = project(&fs::read_to_string(&config)?)?;
    // scripts/config lives in the upstream Linux tree and has its own shell
    // interface. Keep its formatting and update semantics for .config.
    let status = Command::new("bash")
        .arg(tree.join("scripts/config"))
        .arg("--file")
        .arg(&config)
        .args(["--set-str", "CMDLINE", &command_line])
        .env("LC_ALL", "C")
        .status()?;
    if !status.success() {
        return Err(format!("Linux scripts/config failed: {status}").into());
    }
    let expected = format!("CONFIG_CMDLINE=\"{command_line}\"");
    if !fs::read_to_string(&config)?
        .lines()
        .any(|line| line == expected)
    {
        return Err("The saved kernel command line did not match".into());
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<OsString> = env::args_os().skip(1).collect();
    let [tree, config] = args.as_slice() else {
        eprintln!("Usage: set-unified-kernel-cmdline PREPARED_LINUX_TREE CONFIG");
        return ExitCode::from(2);
    };
    match run(Path::new(tree), Path::new(config)) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
