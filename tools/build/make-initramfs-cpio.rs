// SPDX-License-Identifier: MIT
use std::collections::HashMap;
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::io::Write;
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::{MetadataExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn command(program: impl AsRef<OsStr>) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

fn path_output(process: &mut Command) -> Result<PathBuf> {
    let output = process.output()?;
    if !output.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            output.status
        )
        .into());
    }
    let path = output
        .stdout
        .strip_suffix(b"\n")
        .ok_or("Malformed path output")?;
    Ok(PathBuf::from(OsString::from_vec(path.to_vec())))
}

fn collect(root: &Path, relative: &Path, paths: &mut Vec<PathBuf>) -> Result<()> {
    paths.push(relative.to_path_buf());
    if fs::symlink_metadata(root.join(relative))?.is_dir() {
        for entry in fs::read_dir(root.join(relative))? {
            collect(root, &relative.join(entry?.file_name()), paths)?;
        }
    }
    Ok(())
}

fn valid(value: &[u8]) -> bool {
    !value
        .iter()
        .any(|byte| byte.is_ascii_control() || byte.is_ascii_whitespace())
}

struct Hardlinks {
    name: Vec<u8>,
    source: PathBuf,
    mode: u32,
    aliases: Vec<Vec<u8>>,
}

fn write_list(root: &Path, list: &Path) -> Result<()> {
    let mut paths = Vec::new();
    collect(root, Path::new("."), &mut paths)?;
    paths.sort_by(|a, b| a.as_os_str().as_bytes().cmp(b.as_os_str().as_bytes()));
    let mut output = File::create_new(list)?;
    let mut index = HashMap::new();
    let mut regular: Vec<Hardlinks> = Vec::new();
    for path in paths {
        let bytes = path.as_os_str().as_bytes();
        if !valid(bytes) || bytes.windows(2).any(|pair| pair == b"${") {
            return Err("Unsupported whitespace, control or expansion in initramfs path".into());
        }
        let mut name = Vec::new();
        if let Some(relative) = bytes.strip_prefix(b"./") {
            name.push(b'/');
            name.extend_from_slice(relative);
        } else {
            name.extend_from_slice(bytes);
        }
        let source = root.join(&path);
        let meta = fs::symlink_metadata(&source)?;
        let mode = meta.permissions().mode() & 0o7777;
        if meta.file_type().is_symlink() {
            let target = fs::read_link(&source)?;
            let target = target.as_os_str().as_bytes();
            if !valid(target) {
                return Err("Unsupported whitespace/control in initramfs link".into());
            }
            output.write_all(b"slink ")?;
            output.write_all(&name)?;
            output.write_all(b" ")?;
            output.write_all(target)?;
            writeln!(output, " {mode:o} 0 0")?;
        } else if meta.is_dir() {
            output.write_all(b"dir ")?;
            output.write_all(&name)?;
            writeln!(output, " {mode:o} 0 0")?;
        } else if meta.is_file() {
            let identity = (meta.dev(), meta.ino());
            match index.get(&identity).copied() {
                Some(position) => {
                    let entry: &mut Hardlinks = &mut regular[position];
                    entry.aliases.push(name);
                }
                None => {
                    index.insert(identity, regular.len());
                    regular.push(Hardlinks {
                        name,
                        source: path,
                        mode,
                        aliases: Vec::new(),
                    });
                }
            }
        } else {
            return Err("Unexpected special file in initramfs source tree".into());
        }
    }
    for entry in regular {
        output.write_all(b"file ")?;
        output.write_all(&entry.name)?;
        output.write_all(b" ")?;
        output.write_all(entry.source.as_os_str().as_bytes())?;
        write!(output, " {:o} 0 0", entry.mode)?;
        for alias in entry.aliases {
            output.write_all(b" ")?;
            output.write_all(&alias)?;
        }
        output.write_all(b"\n")?;
    }
    output.write_all(b"nod /dev/console 0600 0 0 c 5 1\n")?;
    Ok(())
}

fn archive(root: &Path, generator: &Path, output: &Path, epoch: &OsStr) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let generator = fs::canonicalize(generator)?;
    let output = path_output(command("realpath").args(["-m", "--"]).arg(output))?;
    let epoch = epoch
        .to_str()
        .filter(|value| {
            value.len() <= 10
                && value.parse::<u32>().is_ok()
                && value.bytes().all(|byte| byte.is_ascii_digit())
        })
        .ok_or("Invalid initramfs epoch")?;
    let generator_meta = fs::metadata(&generator)?;
    if root == Path::new("/")
        || !root.is_dir()
        || !generator_meta.is_file()
        || generator_meta.permissions().mode() & 0o111 == 0
        || !fs::symlink_metadata(root.join("dev"))?.is_dir()
        || fs::symlink_metadata(root.join("dev/console")).is_ok()
        || output.starts_with(&root)
        || fs::symlink_metadata(&output).is_ok()
    {
        return Err("Invalid initramfs source, console, generator or output".into());
    }
    let mut pattern = output.clone().into_os_string();
    pattern.push(".work.XXXXXX");
    let work = Scratch(path_output(command("mktemp").arg("-d").arg(pattern))?);
    let list = work.0.join("list");
    let compressed = work.0.join("archive.gz");
    write_list(&root, &list)?;
    let destination = File::create_new(&compressed)?;
    let mut generator = command(generator)
        .current_dir(&root)
        .args(["-t", epoch])
        .arg(list)
        .stdout(Stdio::piped())
        .spawn()?;
    let gzip = command("gzip")
        .args(["-n", "-9"])
        .stdin(generator.stdout.take().ok_or("Missing generator output")?)
        .stdout(destination)
        .status();
    let generated = generator.wait()?;
    if !generated.success() || !gzip?.success() {
        return Err("Initramfs archive generation failed".into());
    }
    if !command("gzip")
        .arg("-t")
        .arg(&compressed)
        .status()?
        .success()
    {
        return Err("Corrupt generated initramfs gzip stream".into());
    }
    fs::hard_link(compressed, output)?;
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [root, generator, output, epoch] = args.as_slice() else {
        return ExitCode::FAILURE;
    };
    match archive(
        Path::new(root),
        Path::new(generator),
        Path::new(output),
        epoch,
    ) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
