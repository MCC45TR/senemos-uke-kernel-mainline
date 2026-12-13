// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, IsTerminal};
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::process::{CommandExt, ExitStatusExt};
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, ExitStatus};
use std::thread;
use std::time::Duration;

#[path = "../build/interrupt.rs"]
mod interrupt;

unsafe extern "C" {
    fn kill(pid: i32, number: i32) -> i32;
    fn getpgrp() -> i32;
}

fn command(program: &OsStr, directory: &Path) -> Command {
    let mut command = Command::new(program);
    command
        .current_dir(directory)
        .env("LC_ALL", "C")
        .process_group(0);
    command
}

fn code(status: ExitStatus) -> u8 {
    status
        .code()
        .or_else(|| status.signal().map(|signal| 128 + signal))
        .unwrap_or(1) as u8
}

type Result<T> = std::result::Result<T, Failure>;

struct Failure {
    code: u8,
    message: Option<String>,
}

impl Failure {
    fn exit(code: u8) -> Self {
        Self {
            code,
            message: None,
        }
    }

    fn explain(code: u8, message: impl Into<String>) -> Self {
        Self {
            code,
            message: Some(message.into()),
        }
    }
}

impl From<io::Error> for Failure {
    fn from(error: io::Error) -> Self {
        Self::explain(1, error.to_string())
    }
}

fn checked(process: &mut Command) -> Result<()> {
    let status = process.status()?;
    if status.success() {
        Ok(())
    } else {
        Err(Failure::exit(code(status)))
    }
}

fn check_interrupted() -> Result<()> {
    match interrupt::received() {
        Some(signal) => Err(Failure::exit((128 + signal) as u8)),
        None => Ok(()),
    }
}

fn child_status(process: &mut Command) -> Result<()> {
    check_interrupted()?;
    let interactive = io::stdin().is_terminal();
    if interactive {
        process.process_group(unsafe { getpgrp() });
    }
    let mut child = process.spawn().map_err(|error| match error.kind() {
        io::ErrorKind::NotFound => Failure::explain(127, error.to_string()),
        io::ErrorKind::PermissionDenied => Failure::explain(126, error.to_string()),
        _ => error.into(),
    })?;
    loop {
        if let Some(signal) = interrupt::received() {
            // The wrapped command and its descendants are in a separate
            // process group. Stop them before reversing the source changes.
            let pid = child.id() as i32;
            unsafe { kill(if interactive { pid } else { -pid }, signal) };
            child.wait()?;
            return Err(Failure::exit((128 + signal) as u8));
        }
        if let Some(status) = child.try_wait()? {
            return if status.success() {
                Ok(())
            } else {
                Err(Failure::exit(code(status)))
            };
        }
        thread::sleep(Duration::from_millis(20));
    }
}

fn checksum(directory: &Path, manifest: &Path, quiet: bool) -> Result<()> {
    let mut child = command(OsStr::new("sha256sum"), directory);
    if quiet {
        child.arg("--quiet");
    }
    checked(child.args(["--strict", "-c"]).arg(manifest))
}

#[derive(Clone, Copy)]
enum PatchFiles {
    Series,
    Directory { numbered: bool },
}

#[derive(Clone, Copy)]
struct Layer {
    files: PatchFiles,
    preimages: Option<&'static str>,
    postimages: bool,
    post_after: bool,
    whitespace: &'static str,
    reverse_whitespace: bool,
    quiet: bool,
    absent: Option<&'static str>,
    check_dpu: bool,
}

const STANDARD: Layer = Layer {
    files: PatchFiles::Series,
    preimages: Some("preimages.sha256"),
    postimages: true,
    post_after: true,
    whitespace: "--whitespace=error-all",
    reverse_whitespace: false,
    quiet: false,
    absent: None,
    check_dpu: false,
};

fn patch_files(assets: &Path, files: PatchFiles) -> Result<Vec<PathBuf>> {
    if let PatchFiles::Directory { numbered } = files {
        let mut paths = Vec::new();
        for entry in fs::read_dir(assets.join("patches"))? {
            let entry = entry?;
            let name = entry.file_name();
            let bytes = name.as_bytes();
            if bytes.ends_with(b".patch")
                && (!numbered || matches!(bytes, [b'0', b'1'..=b'5', b'-', ..]))
            {
                paths.push(entry.path());
            }
        }
        paths.sort();
        if paths.is_empty() {
            return Err(Failure::explain(1, "The patch directory is empty"));
        }
        return Ok(paths);
    }
    let mut series = BufReader::new(File::open(assets.join("series"))?);
    let mut line = Vec::new();
    let mut paths = Vec::new();
    while series.read_until(b'\n', &mut line)? != 0 {
        let name = line
            .strip_suffix(b"\n")
            .ok_or_else(|| Failure::explain(1, "Unterminated patch series entry"))?;
        let path = Path::new(OsStr::from_bytes(name));
        if name.is_empty()
            || path.is_absolute()
            || path
                .components()
                .any(|part| part == std::path::Component::ParentDir)
        {
            return Err(Failure::explain(1, "Invalid path in patch series"));
        }
        paths.push(assets.join(path));
        line.clear();
    }
    Ok(paths)
}

struct MergedPatch {
    path: PathBuf,
    retain: bool,
}

impl MergedPatch {
    fn create(tree: &Path, paths: Vec<PathBuf>) -> Result<Self> {
        let output = command(OsStr::new("mktemp"), tree).output()?;
        if !output.status.success() {
            return Err(Failure::exit(code(output.status)));
        }
        let name = output
            .stdout
            .strip_suffix(b"\n")
            .ok_or_else(|| Failure::explain(1, "Invalid mktemp output"))?;
        let patch = Self {
            path: PathBuf::from(OsString::from_vec(name.to_vec())),
            retain: false,
        };
        let mut merged = File::options().write(true).open(&patch.path)?;
        for path in paths {
            io::copy(&mut File::open(path)?, &mut merged)?;
        }
        Ok(patch)
    }
}

impl Drop for MergedPatch {
    fn drop(&mut self) {
        if !self.retain {
            let _ = fs::remove_file(&self.path);
        }
    }
}

fn require_absent(tree: &Path, absent: Option<&str>) -> Result<()> {
    if let Some(absent) = absent {
        match fs::symlink_metadata(tree.join(absent)) {
            Ok(_) => {
                return Err(Failure::explain(
                    1,
                    format!("Unexpected existing source {absent}"),
                ))
            }
            Err(error) if error.kind() == io::ErrorKind::NotFound => {}
            Err(error) => return Err(error.into()),
        }
    }
    Ok(())
}

fn file_digest(directory: &Path, file: &Path, expected: &str) -> Result<()> {
    let hashes = command(OsStr::new("sha256sum"), directory)
        .arg("--")
        .arg(file)
        .output()?;
    if !hashes.status.success() || hashes.stdout.get(..64) != Some(expected.as_bytes()) {
        return Err(Failure::explain(
            1,
            format!("Source digest differs: {}", file.display()),
        ));
    }
    Ok(())
}

fn unified_bootargs(args: &[OsString]) -> Result<()> {
    let [assets, tree, program, arguments @ ..] = args else {
        return Err(Failure::explain(
            1,
            "Usage: unified bootargs layer KERNEL_TREE COMMAND [ARG...]",
        ));
    };
    let assets = fs::canonicalize(assets)?;
    let tree = fs::canonicalize(tree)?;
    if tree == Path::new("/") || !tree.is_dir() {
        return Err(Failure::explain(1, "Expected a staged Linux tree"));
    }
    let directory = tree.join("arch/arm64/kernel");
    let selector = directory.join("uke-root-selector.h");
    let header = directory.join("uke-unified-bootargs.h");
    require_absent(&directory, Some("uke-unified-bootargs.h"))?;
    let metadata = fs::symlink_metadata(&selector)?;
    if !metadata.is_file() {
        return Err(Failure::explain(
            1,
            "The root selector is not a regular file",
        ));
    }
    checksum(&assets, Path::new("SHA256SUMS"), true)?;
    const PRE: &str = "c9d89868ba59eb70d042bbb3f70f8c036a3b45004e9f82c2a2accd1bb7cde94d";
    const POST: &str = "ff3c987f86455ba58363b40a3e9ad144f0689044dca889ebae811d25f67518be";
    file_digest(&tree, &selector, PRE)?;
    let created = command(OsStr::new("mktemp"), &tree)
        .arg("-d")
        .arg(directory.join(".uke-unified.XXXXXXXX"))
        .output()?;
    if !created.status.success() {
        return Err(Failure::exit(code(created.status)));
    }
    let work = PathBuf::from(OsString::from_vec(
        created
            .stdout
            .strip_suffix(b"\n")
            .ok_or_else(|| Failure::explain(1, "Invalid staging directory"))?
            .to_vec(),
    ));
    let saved = work.join("legacy.h");
    let projected = work.join("selector.h");
    let source_header = assets.join("uke-unified-bootargs.h");
    let mut applied = false;
    let result = (|| {
        checked(
            command(OsStr::new("cp"), &tree)
                .args(["-p", "--"])
                .arg(&selector)
                .arg(&saved),
        )?;
        checked(
            command(OsStr::new("patch"), &tree)
                .args(["-s", "-o"])
                .arg(&projected)
                .arg(&selector)
                .arg(assets.join("root-selector.patch")),
        )?;
        file_digest(&tree, &projected, POST)?;
        check_interrupted()?;
        applied = true;
        checked(
            command(OsStr::new("install"), &tree)
                .args(["-m644", "--"])
                .arg(&source_header)
                .arg(&header),
        )?;
        fs::set_permissions(
            &projected,
            fs::Permissions::from_mode(metadata.permissions().mode()),
        )?;
        fs::rename(&projected, &selector)?;
        child_status(command(program, &tree).args(arguments))?;
        file_digest(&tree, &selector, POST)?;
        checked(
            command(OsStr::new("cmp"), &tree)
                .arg("--")
                .arg(&source_header)
                .arg(&header),
        )?;
        check_interrupted()
    })();
    if applied {
        let reverted = fs::rename(&saved, &selector);
        let removed = match fs::remove_file(&header) {
            Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(()),
            result => result,
        };
        if reverted.is_err() || removed.is_err() {
            return Err(Failure::explain(
                44,
                format!(
                    "Unified bootarg source restoration requires {}",
                    work.display()
                ),
            ));
        }
    }
    fs::remove_dir_all(work)?;
    result
}

fn camera_flash_config(args: &[OsString]) -> Result<()> {
    let [tree, assets, program, arguments @ ..] = args else {
        return Err(Failure::explain(
            1,
            "Expected a tree, layer directory and child command",
        ));
    };
    let caller = env::current_dir()?;
    let tree = fs::canonicalize(tree)?;
    let assets = fs::canonicalize(assets)?;
    checksum(&tree, &assets.join("config-preimage.sha256"), false)?;
    let config = tree.join("native-generated/camera-streams/camera-stream-config.sh");
    let mut template = config.clone().into_os_string();
    template.push(".saved.XXXXXXXX");
    let created = command(OsStr::new("mktemp"), &tree)
        .arg(template)
        .output()?;
    if !created.status.success() {
        return Err(Failure::exit(code(created.status)));
    }
    let backup = PathBuf::from(OsString::from_vec(
        created
            .stdout
            .strip_suffix(b"\n")
            .ok_or_else(|| Failure::explain(1, "Invalid camera configuration backup path"))?
            .to_vec(),
    ));
    if let Err(error) = checked(
        command(OsStr::new("cp"), &tree)
            .args(["-p", "--"])
            .arg(&config)
            .arg(&backup),
    ) {
        let _ = fs::remove_file(&backup);
        return Err(error);
    }
    let result = (|| {
        check_interrupted()?;
        checked(
            command(OsStr::new("cp"), &tree)
                .arg("--")
                .arg(assets.join("camera-stream-flash-config.sh"))
                .arg(&config),
        )?;
        child_status(command(program, &caller).args(arguments))
    })();
    if fs::rename(&backup, &config).is_err() {
        return Err(Failure::explain(
            44,
            format!(
                "Camera configuration restoration failed at {}",
                backup.display()
            ),
        ));
    }
    result
}

fn with_layer(args: &[OsString]) -> Result<()> {
    let (layer, args) = if let [option, name, args @ ..] = args {
        if option == "--profile" {
            let whitespace = "--whitespace=error";
            let layer = match name.to_str() {
                Some("ufs-mcq") => Layer {
                    post_after: false,
                    whitespace,
                    reverse_whitespace: true,
                    ..STANDARD
                },
                Some("dpu-dspp") => Layer {
                    preimages: None,
                    postimages: false,
                    post_after: false,
                    whitespace,
                    reverse_whitespace: true,
                    check_dpu: true,
                    ..STANDARD
                },
                Some("reliability") => Layer {
                    files: PatchFiles::Directory { numbered: true },
                    preimages: Some("base.sha256"),
                    whitespace,
                    reverse_whitespace: true,
                    quiet: true,
                    ..STANDARD
                },
                Some("dock") => Layer {
                    files: PatchFiles::Directory { numbered: false },
                    preimages: Some("base.sha256"),
                    whitespace,
                    reverse_whitespace: true,
                    quiet: true,
                    absent: Some("include/linux/power/uke-typec.h"),
                    ..STANDARD
                },
                _ => return Err(Failure::explain(1, "Unknown patch layer profile")),
            };
            (layer, args)
        } else {
            (STANDARD, args)
        }
    } else {
        (STANDARD, args)
    };
    let [tree, assets, program, children @ ..] = args else {
        return Err(Failure::explain(
            1,
            "Usage: with-patch-layer KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]",
        ));
    };
    let tree = fs::canonicalize(tree)?;
    let assets = fs::canonicalize(assets)?;
    if tree == assets {
        return Err(Failure::explain(
            1,
            "The kernel and layer directories must differ",
        ));
    }
    let preimages = layer.preimages.map(|name| assets.join(name));
    let postimages = assets.join("postimages.sha256");
    require_absent(&tree, layer.absent)?;
    checksum(&assets, Path::new("SHA256SUMS"), false)?;
    if let Some(preimages) = &preimages {
        checksum(&tree, preimages, false)?;
    }
    let mut patch = MergedPatch::create(&tree, patch_files(&assets, layer.files)?)?;
    let git = OsStr::new("git");
    checked(
        command(git, &tree)
            .args(["apply", "--check", layer.whitespace])
            .arg(&patch.path),
    )?;
    check_interrupted()?;
    // Let Git complete an in-flight application even when the caller is
    // interrupted. Record the outcome before deciding whether to unwind.
    checked(
        command(git, &tree)
            .args(["apply", layer.whitespace])
            .arg(&patch.path),
    )?;
    let result = (|| {
        check_interrupted()?;
        if layer.postimages {
            checksum(&tree, &postimages, false)?;
        }
        if layer.check_dpu {
            checked(command(OsStr::new("grep"), &tree).args([
                "-Fq",
                "dspp_optional = !topology.num_dspp;",
                "drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c",
            ]))?;
        }
        child_status(command(program, &tree).args(children))?;
        if layer.post_after {
            checksum(&tree, &postimages, layer.quiet)?;
        }
        check_interrupted()
    })();
    let mut reverse = command(git, &tree);
    reverse.args(["apply", "--reverse"]);
    if layer.reverse_whitespace {
        reverse.arg(layer.whitespace);
    }
    let restore = checked(reverse.arg(&patch.path)).and_then(|()| {
        if let Some(preimages) = &preimages {
            checksum(&tree, preimages, layer.quiet)?;
        }
        require_absent(&tree, layer.absent)
    });
    if restore.is_err() {
        patch.retain = true;
        return Err(Failure::explain(
            44,
            format!(
                "Source reversal needs examination with {}",
                patch.path.display()
            ),
        ));
    }
    result.and_then(|()| check_interrupted())
}

fn main() -> ExitCode {
    let args = env::args_os().skip(1).collect::<Vec<_>>();
    let result = interrupt::install()
        .map_err(Failure::from)
        .and_then(|()| match args.as_slice() {
            [mode, args @ ..] if mode == "--unified-bootargs" => unified_bootargs(args),
            [mode, args @ ..] if mode == "--flash-config" => camera_flash_config(args),
            args => with_layer(args),
        });
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            if let Some(message) = error.message {
                eprintln!("{message}");
            }
            ExitCode::from(error.code)
        }
    }
}
