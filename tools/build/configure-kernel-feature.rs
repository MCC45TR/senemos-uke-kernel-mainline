// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs;
use std::io::{self, Write};
use std::os::unix::ffi::OsStringExt;
use std::os::unix::process::ExitStatusExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode};

mod interrupt;
type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

const DM_DISABLED: [&str; 3] = [
    "# CONFIG_DM_VERITY_FEC is not set",
    "# CONFIG_DM_SNAPSHOT is not set",
    "# CONFIG_DM_DEFAULT_KEY is not set",
];
const DM_ENABLED: [&str; 3] = [
    "CONFIG_DM_VERITY_FEC=y",
    "CONFIG_DM_SNAPSHOT=m",
    "CONFIG_DM_DEFAULT_KEY=m",
];
const CS_DISABLED: [&str; 2] = [
    "# CONFIG_CORESIGHT_SOURCE_ETM4X is not set",
    "# CONFIG_PID_IN_CONTEXTIDR is not set",
];
const CS_ENABLED: [&str; 4] = [
    "CONFIG_CORESIGHT_SOURCE_ETM4X=m",
    "CONFIG_PID_IN_CONTEXTIDR=y",
    "# CONFIG_ETM4X_IMPDEF_FEATURE is not set",
    "# CONFIG_CORESIGHT_TRBE is not set",
];

fn count(config: &str, option: &str) -> usize {
    config
        .split_terminator('\n')
        .filter(|line| *line == option)
        .count()
}

fn project(config: &str, enabled: &[&str], disabled: &[&str]) -> (String, bool) {
    let mut result = String::new();
    for line in config.split_terminator('\n') {
        match enabled.iter().position(|entry| *entry == line) {
            Some(index) if index < disabled.len() => result.push_str(disabled[index]),
            Some(_) => continue,
            None => result.push_str(line),
        }
        result.push('\n');
    }
    let exact = enabled.iter().all(|entry| count(config, entry) == 1);
    (result, exact)
}

fn run(command: &mut Command) -> Result<()> {
    if let Some(signal) = interrupt::received() {
        return Err(format!("Configuration interrupted by signal {signal}").into());
    }
    let status = command.env("LC_ALL", "C").status()?;
    if !status.success() {
        return Err(format!(
            "{} failed: {status}",
            command.get_program().to_string_lossy()
        )
        .into());
    }
    if let Some(signal) = interrupt::received().or_else(|| status.signal()) {
        return Err(format!("Configuration interrupted by signal {signal}").into());
    }
    Ok(())
}

fn out_arg(path: &Path) -> OsString {
    let mut output = OsString::from("O=");
    output.push(path);
    output
}

fn configure_coresight(tree: &Path, build: &Path, arguments: &[OsString]) -> Result<()> {
    let config = build.join(".config");
    let before = build.join("uke-coresight-cpu.before.config");
    let projected = build.join("uke-coresight-cpu.projected.config");
    let original = fs::read_to_string(&config)?;
    for option in [
        "CONFIG_CORESIGHT=m",
        "CONFIG_CORESIGHT_LINKS_AND_SINKS=m",
        "CONFIG_CORESIGHT_LINK_AND_SINK_TMC=m",
        CS_DISABLED[0],
        CS_DISABLED[1],
    ] {
        if count(&original, option) != 1 {
            return Err(format!("Unexpected CoreSight input option: {option}").into());
        }
    }
    if fs::symlink_metadata(&before).is_ok() || fs::symlink_metadata(&projected).is_ok() {
        return Err("CoreSight configuration receipts already exist".into());
    }
    fs::copy(&config, &before)?;
    run(Command::new("bash")
        .arg(tree.join("scripts/config"))
        .arg("--file")
        .arg(&config)
        .args(["--module", "CORESIGHT_SOURCE_ETM4X"]))?;
    run(Command::new("make")
        .args(["-s", "-C"])
        .arg(tree)
        .arg(out_arg(build))
        .args(arguments)
        .arg("olddefconfig"))?;
    let (normalized, valid) = project(&fs::read_to_string(&config)?, &CS_ENABLED, &CS_DISABLED);
    if !valid {
        return Err("Expected exactly one resolved copy of each CoreSight option".into());
    }
    fs::write(projected, &normalized)?;
    if normalized != original {
        return Err("CoreSight changed an unrelated configuration option".into());
    }
    Ok(())
}

fn configure_dm(tree: &Path, build: &Path, arguments: &[OsString]) -> Result<()> {
    let config = build.join(".config");
    let original = fs::read_to_string(&config)?;
    for option in [
        "CONFIG_BLK_DEV_DM=m",
        "CONFIG_DM_BUFIO=m",
        "CONFIG_DM_VERITY=m",
        "CONFIG_REED_SOLOMON=y",
        "CONFIG_REED_SOLOMON_DEC8=y",
        "CONFIG_BLK_INLINE_ENCRYPTION=y",
        "CONFIG_FS_ENCRYPTION_INLINE_CRYPT=y",
    ] {
        if count(&original, option) == 0 {
            return Err(format!("Missing device-mapper prerequisite: {option}").into());
        }
    }
    for (enabled, disabled) in DM_ENABLED.iter().zip(DM_DISABLED) {
        if count(&original, enabled) + count(&original, disabled) != 1 {
            return Err(format!("Missing or ambiguous Kconfig option: {enabled}").into());
        }
    }
    if DM_ENABLED
        .iter()
        .all(|option| count(&original, option) == 1)
    {
        return Ok(());
    }
    let backup = Command::new("mktemp")
        .arg("-d")
        .arg(build.join(".android-device-mapper.XXXXXXXX"))
        .output()?;
    if !backup.status.success() {
        return Err("Could not save the original device-mapper configuration".into());
    }
    let backup = PathBuf::from(OsString::from_vec(
        backup
            .stdout
            .strip_suffix(b"\n")
            .ok_or("Malformed backup path")?
            .to_vec(),
    ));
    let path = backup.join("before");
    let saved = run(Command::new("cp")
        .args(["-p", "--"])
        .arg(&config)
        .arg(&path));
    if let Err(error) = saved {
        fs::remove_dir_all(backup)?;
        return Err(error);
    }
    let result: Result<()> = (|| {
        run(Command::new("bash")
            .arg(tree.join("scripts/config"))
            .arg("--file")
            .arg(&config)
            .args([
                "--enable",
                "DM_VERITY_FEC",
                "--module",
                "DM_SNAPSHOT",
                "--module",
                "DM_DEFAULT_KEY",
            ]))?;
        run(Command::new("make")
            .arg("-C")
            .arg(tree)
            .arg(out_arg(build))
            .args(arguments)
            .arg("olddefconfig"))?;
        let updated = fs::read_to_string(&config)?;
        if !DM_ENABLED.iter().all(|option| count(&updated, option) > 0) {
            return Err(
                "The requested device-mapper options are missing after olddefconfig".into(),
            );
        }
        let unrelated = |line: &&str| !DM_ENABLED.contains(line) && !DM_DISABLED.contains(line);
        if !original
            .split_terminator('\n')
            .filter(unrelated)
            .eq(updated.split_terminator('\n').filter(unrelated))
        {
            return Err("Device-mapper changed an unrelated configuration option".into());
        }
        Ok(())
    })();
    if result.is_err()
        && !Command::new("cp")
            .args(["-p", "--"])
            .arg(&path)
            .arg(&config)
            .status()?
            .success()
    {
        eprintln!("The original Kconfig is retained at {}", path.display());
        std::process::exit(44);
    }
    fs::remove_dir_all(backup)?;
    result
}

fn execute(args: &[OsString]) -> Result<()> {
    let [mode, args @ ..] = args else {
        return Err("Missing configuration mode".into());
    };
    if let [path] = args {
        let (enabled, disabled) = if mode == "project-coresight" {
            (&CS_ENABLED[..], &CS_DISABLED[..])
        } else if mode == "project-dm" {
            (&DM_ENABLED[..], &DM_DISABLED[..])
        } else {
            return Err("Missing kernel tree and build path".into());
        };
        let (projected, valid) = project(&fs::read_to_string(path)?, enabled, disabled);
        if mode == "project-dm" || valid {
            io::stdout().lock().write_all(projected.as_bytes())?;
        }
        if !valid {
            return Err("Unexpected resolved configuration".into());
        }
        return Ok(());
    }
    let [tree, build, arguments @ ..] = args else {
        return Err("Missing kernel tree and build path".into());
    };
    let tree = fs::canonicalize(Path::new(tree))?;
    let build = fs::canonicalize(Path::new(build))?;
    match mode.as_os_str() {
        mode if mode == OsStr::new("configure-coresight") => {
            configure_coresight(&tree, &build, arguments)
        }
        mode if mode == OsStr::new("configure-dm") => configure_dm(&tree, &build, arguments),
        _ => Err("Unknown configuration mode".into()),
    }
}

fn main() -> ExitCode {
    let result = interrupt::install()
        .map_err(Into::into)
        .and_then(|()| execute(&env::args_os().skip(1).collect::<Vec<_>>()));
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            interrupt::received().map_or(ExitCode::FAILURE, |signal| {
                ExitCode::from((128 + signal) as u8)
            })
        }
    }
}
