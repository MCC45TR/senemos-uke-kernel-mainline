// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::OsString;
use std::fs;
use std::path::Path;
use std::process::ExitCode;

const REQUIRED: &[&str] = &[
    "PREEMPT",
    "PREEMPT_DYNAMIC",
    "CPU_FREQ",
    "CPU_FREQ_GOV_SCHEDUTIL",
    "CPU_FREQ_DEFAULT_GOV_SCHEDUTIL",
    "ENERGY_MODEL",
    "UCLAMP_TASK",
    "UCLAMP_TASK_GROUP",
    "LRU_GEN",
    "LRU_GEN_ENABLED",
    "BPF",
    "BPF_SYSCALL",
    "BPF_JIT",
    "BPF_JIT_ALWAYS_ON",
    "BPF_JIT_DEFAULT_ON",
    "DEBUG_INFO_DWARF5",
    "DEBUG_INFO_BTF",
    "SCHED_CLASS_EXT",
    "KALLSYMS_ALL",
    "FUNCTION_TRACER",
];

fn check(args: &[OsString]) -> Result<(), (u8, String)> {
    let (file, mode) = match args {
        [file] => (file, None),
        [file, mode] => (file, Some(mode)),
        _ => return Err((64, "Expected .config [--thinlto]".into())),
    };
    if !Path::new(file).is_file() {
        return Err((
            66,
            format!(
                "Missing resolved configuration: {}",
                Path::new(file).display()
            ),
        ));
    }
    let thin = match mode {
        None => false,
        Some(mode) if mode == "--thinlto" => true,
        _ => return Err((64, String::new())),
    };
    let config = fs::read(file).map_err(|error| (1, error.to_string()))?;
    let enabled = |symbol: &str| {
        let value = format!("CONFIG_{symbol}=y");
        config
            .split(|byte| *byte == b'\n')
            .any(|line| line == value.as_bytes())
    };
    for symbol in REQUIRED {
        if !enabled(symbol) {
            return Err((
                1,
                format!("Performance candidate Kconfig unresolved: CONFIG_{symbol}"),
            ));
        }
    }
    for symbol in ["DEBUG_INFO_NONE", "DEBUG_INFO_REDUCED", "LTO_CLANG_FULL"] {
        if enabled(symbol) {
            return Err((1, format!("Incompatible option enabled: CONFIG_{symbol}")));
        }
    }
    if thin {
        if !enabled("LTO_CLANG_THIN") {
            return Err((1, "ThinLTO not resolved".into()));
        }
        if enabled("LTO_NONE") {
            return Err((1, "LTO_NONE conflicts with ThinLTO".into()));
        }
    } else if !enabled("LTO_NONE") {
        return Err((1, "Base cohort must retain LTO_NONE".into()));
    }
    Ok(())
}

fn main() -> ExitCode {
    match check(&env::args_os().skip(1).collect::<Vec<_>>()) {
        Ok(()) => {
            println!("Resolved Uke experimental performance configuration passed (host-only)");
            ExitCode::SUCCESS
        }
        Err((code, message)) => {
            if !message.is_empty() {
                eprintln!("{message}");
            }
            ExitCode::from(code)
        }
    }
}
