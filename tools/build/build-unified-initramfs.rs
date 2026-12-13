// SPDX-License-Identifier: MIT
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, DirBuilder, File};
use std::io::{self, Read};
use std::os::unix::fs::{symlink, DirBuilderExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const PAYLOAD_LIMIT: u64 = 64 * 1024 * 1024;
const ARCHIVE_LIMIT: u64 = 128 * 1024 * 1024;

struct OutputDirectory {
    path: PathBuf,
    complete: bool,
}

impl OutputDirectory {
    fn create(path: &Path) -> io::Result<Self> {
        DirBuilder::new().mode(0o700).create(path)?;
        Ok(Self {
            path: path.into(),
            complete: false,
        })
    }
}

impl Drop for OutputDirectory {
    fn drop(&mut self) {
        if !self.complete {
            let _ = fs::remove_dir_all(&self.path);
        }
    }
}

fn command(program: impl AsRef<OsStr>) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

type Error = Box<dyn std::error::Error>;
type Result<T> = std::result::Result<T, Error>;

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

fn check(process: &mut Command) -> Result<()> {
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

fn executable(path: &Path) -> Result<PathBuf> {
    let path = fs::canonicalize(path)?;
    let meta = fs::metadata(&path)?;
    if !meta.is_file() || meta.permissions().mode() & 0o111 == 0 {
        return Err("Input is not an executable file".into());
    }
    Ok(path)
}

fn identity(value: &OsStr) -> Result<&str> {
    let value = value.to_str().ok_or("Invalid boot identity")?;
    let plain =
        |byte: u8| byte.is_ascii_lowercase() || byte.is_ascii_digit() || b"_-".contains(&byte);
    if value.len() > 63
        || !value.bytes().next().is_some_and(plain)
        || !value.bytes().all(|byte| byte == b'.' || plain(byte))
    {
        return Err("Invalid boot identity".into());
    }
    Ok(value)
}

fn sha256(path: &Path) -> Result<String> {
    let hash = output(command("sha256sum").stdin(File::open(path)?))?;
    let digest = hash
        .split_ascii_whitespace()
        .next()
        .ok_or("Missing SHA-256 digest")?;
    if digest.len() != 64 || !digest.bytes().all(|byte| byte.is_ascii_hexdigit()) {
        return Err("Invalid SHA-256 digest".into());
    }
    Ok(digest.into())
}

fn payload(target: &str, profile: &str, path: &Path) -> Result<String> {
    let metadata = fs::metadata(path)?;
    let compressed = metadata.len();
    if !metadata.is_file() || compressed == 0 || compressed > PAYLOAD_LIMIT {
        return Err("Compressed payload exceeds its size limit".into());
    }
    let mut gzip = command("gzip")
        .args(["-dc", "--"])
        .arg(path)
        .stdout(Stdio::piped())
        .spawn()?;
    let archive = io::copy(
        &mut gzip
            .stdout
            .take()
            .ok_or("Missing gzip output")?
            .take(ARCHIVE_LIMIT + 1),
        &mut io::sink(),
    );
    if archive.as_ref().map_or(true, |size| *size > ARCHIVE_LIMIT) {
        let _ = gzip.kill();
    }
    let status = gzip.wait()?;
    let archive = archive?;
    if !status.success() || archive == 0 || archive > ARCHIVE_LIMIT {
        return Err("Invalid gzip payload or decompressed payload exceeds its size limit".into());
    }
    Ok(format!(
        "{target} {profile} {compressed} {archive} {}\n",
        sha256(path)?
    ))
}

fn architecture(dispatcher: &Path) -> Result<&'static str> {
    if output(command("readelf").args(["-lW", "--"]).arg(dispatcher))?.contains("INTERP")
        || output(command("readelf").args(["-dW", "--"]).arg(dispatcher))?.contains("NEEDED")
    {
        return Err("The dispatcher must be statically linked".into());
    }
    let header = output(command("readelf").args(["-hW", "--"]).arg(dispatcher))?;
    match header
        .lines()
        .find_map(|line| line.trim_start().strip_prefix("Machine:").map(str::trim))
    {
        Some("AArch64") => Ok("aarch64"),
        Some("Advanced Micro Devices X86-64") => Ok("x86_64"),
        other => Err(format!("Unsupported dispatcher machine {other:?}").into()),
    }
}

const ARCHIVE_INPUTS: &str = concat!(
    "dir /dev 0755 0 0\n",
    "nod /dev/console 0600 0 0 c 5 1\n",
    "dir /.uke-dispatch 0700 0 0\n",
    "file /init selector 0755 0 0\n",
    "file /.uke-dispatch/manifest manifest 0400 0 0\n",
    "file /.uke-dispatch/linux.cpio.gz linux 0400 0 0\n",
    "file /.uke-dispatch/android.cpio.gz android 0400 0 0\n",
);

fn compose(
    generator: &Path,
    epoch: &str,
    dispatcher: &Path,
    linux: &Path,
    android: &Path,
    output: &Path,
) -> Result<PathBuf> {
    let work = OutputDirectory::create(&output.join(".compose"))?;
    for (name, target) in [
        ("selector", dispatcher),
        ("linux", linux),
        ("android", android),
        ("manifest", Path::new("../manifest")),
    ] {
        symlink(target, work.path.join(name))?;
    }
    fs::write(work.path.join("inputs"), ARCHIVE_INPUTS)?;
    let archive = output.join("unified-initramfs.cpio.gz");
    let file = File::create_new(&archive)?;
    let mut producer = command(generator)
        .current_dir(&work.path)
        .args(["-t", epoch, "inputs"])
        .stdout(Stdio::piped())
        .spawn()?;
    let compressed = check(
        command("gzip")
            .args(["-n", "-9"])
            .stdin(
                producer
                    .stdout
                    .take()
                    .ok_or("Missing initramfs builder output")?,
            )
            .stdout(file),
    );
    let producer_status = producer.wait()?;
    compressed?;
    if !producer_status.success() {
        return Err(format!("Initramfs builder failed: {producer_status}").into());
    }
    Ok(archive)
}

fn build(args: &[OsString]) -> Result<()> {
    let [generator, dispatcher, linux, android, release, bootstrap, epoch, output_path, verifier @ ..] =
        args
    else {
        return Err("Missing required build parameters".into());
    };
    let generator = executable(Path::new(generator))?;
    let dispatcher = executable(Path::new(dispatcher))?;
    let linux = fs::canonicalize(linux)?;
    let android = fs::canonicalize(android)?;
    let release = identity(release)?;
    let bootstrap = identity(bootstrap)?;
    let epoch = epoch
        .to_str()
        .filter(|value| {
            value.len() <= 10
                && value.bytes().all(|byte| byte.is_ascii_digit())
                && value.parse::<u32>().is_ok()
        })
        .ok_or("Invalid build epoch")?;
    let architecture = architecture(&dispatcher)?;
    let (inspector, verify) = match verifier {
        [] if architecture == env::consts::ARCH => (None, "--verify"),
        [] => return Err("A foreign-architecture dispatcher needs a host inspector".into()),
        [inspector] if architecture == "aarch64" => {
            (Some(executable(Path::new(inspector))?), "--verify-aarch64")
        }
        _ => return Err("Unexpected host inspector".into()),
    };
    let normalized = output(command("realpath").args(["-m", "--"]).arg(output_path))?;
    let mut output_path = OutputDirectory::create(Path::new(
        normalized
            .strip_suffix('\n')
            .ok_or("Invalid output directory")?,
    ))?;
    let manifest = output_path.path.join("manifest");
    fs::write(
        &manifest,
        format!(
            "uke-unified-payloads 1\n{release}\n{}{}",
            payload("linux", "linux", &linux)?,
            payload("android", bootstrap, &android)?
        ),
    )?;
    check(
        command(inspector.as_deref().unwrap_or(&dispatcher))
            .arg(verify)
            .arg(&manifest)
            .arg(&linux)
            .arg(&android),
    )?;
    let archive = compose(
        &generator,
        epoch,
        &dispatcher,
        &linux,
        &android,
        &output_path.path,
    )?;
    let hash = sha256(&archive)?;
    let report = File::create_new(output_path.path.join("unified-boot-manifest.json"))?;
    check(
        command("jq")
            .args([
                "-n",
                "--arg",
                "release",
                release,
                "--arg",
                "architecture",
                architecture,
                "--arg",
                "initramfs_sha256",
                &hash,
                "--rawfile",
                "manifest",
            ])
            .arg(manifest)
            .arg(
                r#"
            {schema_version: 1, release_id: $release, architecture: $architecture,
             initramfs_sha256: $initramfs_sha256,
             payloads: [$manifest | split("\n")[2:4][] | split(" ") |
               {target_os: .[0], profile_id: .[1], compressed_bytes: (.[2] | tonumber),
                archive_bytes: (.[3] | tonumber), sha256: .[4]}]}
        "#,
            )
            .stdout(report),
    )?;
    for name in [
        "manifest",
        "unified-initramfs.cpio.gz",
        "unified-boot-manifest.json",
    ] {
        fs::set_permissions(
            output_path.path.join(name),
            fs::Permissions::from_mode(0o600),
        )?;
    }
    output_path.complete = true;
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    if !matches!(args.len(), 8 | 9) {
        eprintln!("Usage: build-unified-initramfs GEN_INIT_CPIO DISPATCHER LINUX_GZIP ANDROID_GZIP RELEASE_ID ANDROID_BOOTSTRAP_ID EPOCH NEW_OUTPUT_DIRECTORY [HOST_INSPECTOR]");
        return ExitCode::from(2);
    }
    match build(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
