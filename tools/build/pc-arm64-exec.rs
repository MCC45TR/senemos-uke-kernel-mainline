// SPDX-License-Identifier: GPL-2.0-only
//! Private binfmt interpreter for the offline worker. Preserve direct as well
//! as timeout-wrapped executions of the same instrumented ARM64 fixture.
use std::env;
use std::os::unix::process::CommandExt;
use std::path::Path;
use std::process::Command;

fn main() -> std::io::Result<()> {
    let args = env::args_os().skip(1);
    let mut args = args.peekable();
    let exe = args.peek().ok_or(std::io::ErrorKind::InvalidInput)?;
    let name = Path::new(exe).file_name().and_then(|n| n.to_str());
    let mut runner = "/opt/pc/tools/qemu-aarch64-static";
    if matches!(
        name,
        Some("check" | "legacy-check" | "rescue-check" | "reporter" | "fixture")
    ) {
        let symbols = Command::new("/opt/pc/bin/readelf")
            // Only the final target process may load the guest stdbuf library.
            .env_remove("LD_PRELOAD")
            .env_remove("LD_TRACE_LOADED_OBJECTS")
            .args(["-Ws", "--"])
            .arg(exe)
            .output()?;
        if !symbols.status.success() {
            return Err(std::io::Error::other(
                "cannot inspect ARM64 test executable",
            ));
        }
        if symbols
            .stdout
            .split(u8::is_ascii_whitespace)
            .any(|field| field == b"__asan_init")
        {
            runner = "/opt/pc/bin/pc-sanitizer-guest";
        }
    }
    Err(Command::new(runner).args(args).exec())
}
