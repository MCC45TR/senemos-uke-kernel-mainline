// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::Path;
use std::process::{Command, ExitCode, Stdio};

const UNITS: [&str; 3] = [
    "uke-root-guard.service",
    "uke-initrd-screen.service",
    "uke-userdata-grow.service",
];
const UNIT_DIR: &str = "usr/lib/systemd/system";
type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn command(program: &str) -> Command {
    let mut process = Command::new(program);
    process.env("LC_ALL", "C");
    process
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

fn output(process: &mut Command) -> Result<String> {
    let result = process.output()?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            result.status
        )
        .into());
    }
    Ok(String::from_utf8(result.stdout)?)
}

fn archive_modes(archive: &Path) -> Result<()> {
    let mut gzip = command("gzip")
        .args(["-cd", "--"])
        .arg(archive)
        .stdout(Stdio::piped())
        .spawn()?;
    let listing = output(
        command("cpio")
            .args(["-itv", "--quiet"])
            .args(UNITS.map(|unit| format!("*/{unit}")))
            .stdin(gzip.stdout.take().ok_or("Missing archive stream")?),
    );
    let status = gzip.wait()?;
    let listing = listing?;
    if !status.success() {
        return Err("The initramfs gzip stream did not complete".into());
    }
    for unit in UNITS {
        let expected = format!("{UNIT_DIR}/{unit}");
        let count = listing
            .lines()
            .filter(|line| {
                let mut fields = line.split_ascii_whitespace();
                fields.next() == Some("-rw-r--r--")
                    && fields
                        .last()
                        .is_some_and(|file| file.strip_prefix("./").unwrap_or(file) == expected)
            })
            .count();
        if count != 1 {
            return Err(format!("Unexpected packed mode or multiplicity for {unit}").into());
        }
    }
    Ok(())
}

fn update_modes(base: &Path) -> Result<()> {
    let base = fs::canonicalize(base)?;
    if base == Path::new("/")
        || fs::metadata(base.join("usr/lib/systemd/systemd"))?
            .permissions()
            .mode()
            & 0o111
            == 0
    {
        return Err("Expected a staged systemd initramfs tree".into());
    }
    let dir = base.join(UNIT_DIR);
    if fs::canonicalize(&dir)? != dir {
        return Err("Unexpected systemd unit directory link".into());
    }
    let units = UNITS.map(|unit| dir.join(unit));
    for unit in &units {
        if !fs::symlink_metadata(unit)?.is_file()
            || !fs::read_to_string(unit)?
                .split_terminator('\n')
                .any(|line| line == "[Service]")
        {
            return Err(format!("Unexpected service file {}", unit.display()).into());
        }
    }
    for unit in units {
        fs::set_permissions(unit, fs::Permissions::from_mode(0o644))?;
    }
    Ok(())
}

fn verify_runtime(build: &Path) -> Result<()> {
    let build = fs::canonicalize(build)?;
    archive_modes(&build.join("boot-initramfs.cpio.gz"))?;
    for object in [
        "drivers/power/supply/qcom_battmgr.o",
        "drivers/usb/typec/ucsi/ucsi_glink.o",
        "drivers/soc/qcom/pmic_glink_altmode.o",
        "drivers/gpu/drm/msm/adreno/a6xx_gmu.o",
        "drivers/gpu/drm/panel/panel-xiaomi-o82.o",
        "sound/soc/qcom/qdsp6/q6apm-dai.o",
        "sound/soc/qcom/uke-audio-card.o",
    ] {
        let header = output(
            command("llvm-readelf")
                .current_dir(&build)
                .args(["-h", object]),
        )?;
        if !header.lines().any(|line| {
            line.split_once("Machine:")
                .is_some_and(|(_, name)| name.trim() == "AArch64")
        }) {
            return Err(format!("Expected an AArch64 object: {object}").into());
        }
        run(command("sha256sum").current_dir(&build).arg(object))?;
    }
    let provider = output(
        command("llvm-nm")
            .current_dir(&build)
            .args(["--defined-only", "drivers/power/supply/qcom_battmgr.o"]),
    )?;
    let consumer = output(
        command("llvm-nm")
            .current_dir(&build)
            .args(["-u", "drivers/usb/typec/ucsi/ucsi_glink.o"]),
    )?;
    let queue = output(
        command("llvm-nm")
            .current_dir(&build)
            .args(["-u", "sound/soc/qcom/qdsp6/q6apm-dai.o"]),
    )?;
    for (stream, symbol) in [
        (&provider, " T qcom_battmgr_uke_read_cc_orientation"),
        (&consumer, " U qcom_battmgr_uke_read_cc_orientation"),
        (&queue, " U system_dfl_wq"),
    ] {
        if !stream.lines().any(|line| line.ends_with(symbol)) {
            return Err(format!("Missing compiled symbol: {symbol}").into());
        }
    }
    if queue
        .lines()
        .any(|line| line.ends_with(" U system_unbound_wq"))
    {
        return Err("Unexpected unbound Q6APM workqueue".into());
    }
    let strings = output(
        command("strings")
            .current_dir(&build)
            .arg("sound/soc/qcom/uke-audio-card.o"),
    )?;
    fs::write(build.join("uke-audio-card-strings.txt"), &strings)?;
    if !strings.lines().any(|line| line == "DP0 Jack")
        || !strings.lines().any(|line| line == "mic:uke-4ch-v3")
        || !strings
            .lines()
            .any(|line| line.starts_with("mic:uke-4ch-v4 kernel:"))
    {
        return Err("Missing Uke audio routing strings".into());
    }
    Ok(())
}

fn legacy_q6(assets: &Path) -> Result<()> {
    let assets = fs::canonicalize(assets)?;
    let original = assets.join("q6apm-playback-delivery735.sh");
    let adapted = assets.join("q6apm-playback-dfl-check.sh");
    if !fs::symlink_metadata(&original)?.is_file() || adapted.exists() {
        return Err("Unexpected Q6APM check inputs".into());
    }
    let before = "cancel_work_sync system_unbound_wq; do";
    let after = "cancel_work_sync system_dfl_wq; do";
    let original = fs::read_to_string(original)?;
    if original
        .lines()
        .filter(|line| line.contains(before))
        .count()
        != 1
    {
        return Err("Expected one Q6APM workqueue check".into());
    }
    let transformed = original
        .split_inclusive('\n')
        .map(|line| line.replacen(before, after, 1))
        .collect::<String>();
    fs::write(&adapted, &transformed)?;
    run(command("bash").arg("-n").arg(adapted))?;
    let reversed = transformed
        .split_inclusive('\n')
        .map(|line| line.replacen(after, before, 1))
        .collect::<String>();
    if reversed != original {
        return Err("Could not reverse the Q6APM check transformation".into());
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [mode, path] = args.as_slice() else {
        return ExitCode::FAILURE;
    };
    let path = Path::new(path);
    let result = match mode.to_str() {
        Some("archive-modes") => archive_modes(path),
        Some("update-modes") => update_modes(path),
        Some("verify-runtime") => verify_runtime(path),
        Some("legacy-q6") => legacy_q6(path),
        _ => Err("Unknown dock check".into()),
    };
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
