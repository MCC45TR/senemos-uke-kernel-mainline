// SPDX-License-Identifier: MIT
use std::collections::{BTreeSet, VecDeque};
use std::env;
use std::fs;
use std::io::Write;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const FILES: [(&str, u64); 6] = [
    ("axion-rescue-init", 16_777_216),
    ("switch_root", 1_048_576),
    ("policy", 512),
    ("key.pub", 8192),
    ("manifest.bytes", 65_536),
    ("manifest.sig", 512),
];
const DESTINATIONS: [&str; 6] = [
    "usr/libexec/uke-axion-rescue-init",
    "usr/bin/switch_root",
    "usr/lib/uke-axion-rescue/policy",
    "usr/lib/uke-axion-rescue/key.pub",
    "usr/lib/uke-axion-rescue/manifest.bytes",
    "usr/lib/uke-axion-rescue/manifest.sig",
];
type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn command(program: &str) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

fn output(process: &mut Command) -> Result<Vec<u8>> {
    let result = process.output()?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            result.status
        )
        .into());
    }
    Ok(result.stdout)
}

fn pipe(mut process: Command, data: &[u8]) -> Result<Vec<u8>> {
    let mut child = process
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    let mut input = child.stdin.take().ok_or("Missing pipe input")?;
    let sent = input.write_all(data);
    drop(input);
    let result = child.wait_with_output()?;
    sent?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {}",
            process.get_program().to_string_lossy(),
            result.status
        )
        .into());
    }
    Ok(result.stdout)
}

fn digest(bytes: &[u8]) -> Result<String> {
    let hash = pipe(command("sha256sum"), bytes)?;
    Ok(std::str::from_utf8(hash.get(..64).ok_or("Missing digest")?)?.into())
}

fn hex(value: &str, length: usize) -> bool {
    value.len() == length
        && value
            .bytes()
            .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
}

fn inventory(base: &Path, files: &[&str; 6]) -> Result<String> {
    let mut output = String::new();
    for ((name, _), path) in FILES.iter().zip(files) {
        let bytes = fs::read(base.join(path))?;
        output.push_str(&format!("{}  {name}\n", digest(&bytes)?));
    }
    Ok(output)
}

fn validate_enrollment(inputs: &Path, expected: &str, release: &str, commit: &str) -> Result<()> {
    for (name, limit) in FILES {
        let metadata = fs::symlink_metadata(inputs.join(name))?;
        if !metadata.is_file() || !(1..=limit).contains(&metadata.len()) {
            return Err(format!("Unexpected enrollment input: {name}").into());
        }
    }
    let manifest = inputs.join("SHA256SUMS");
    let metadata = fs::symlink_metadata(&manifest)?;
    if !metadata.is_file() || metadata.len() > 1024 {
        return Err("Invalid rescue input inventory".into());
    }
    let expected_files = fs::read(manifest)?;
    let basenames = FILES.map(|(name, _)| name);
    if digest(&expected_files)? != expected
        || inventory(inputs, &basenames)?.as_bytes() != expected_files
    {
        return Err("Rescue input hashes do not match".into());
    }
    let policy = fs::read_to_string(inputs.join("policy"))?;
    let fields: Vec<_> = policy.split_terminator('\n').collect();
    let ["schema_version=1", cohort, kernel, source, signer] = fields.as_slice() else {
        return Err("Malformed rescue policy".into());
    };
    let cohort = cohort
        .strip_prefix("cohort_id=")
        .filter(|id| hex(id, 32))
        .ok_or("Invalid cohort identity")?;
    let signer = signer
        .strip_prefix("signer_spki_sha256=")
        .filter(|hash| hex(hash, 64))
        .ok_or("Invalid signer identity")?;
    if *kernel != format!("kernel_release={release}")
        || *source != format!("kernel_source_commit={commit}")
        || !policy.ends_with('\n')
        || fs::metadata(inputs.join("manifest.sig"))?.len() != 512
    {
        return Err(
            "The rescue policy does not match the requested kernel or signature format".into(),
        );
    }
    let public_key = inputs.join("key.pub");
    let key = output(
        command("openssl")
            .args(["pkey", "-pubin", "-in"])
            .arg(&public_key)
            .args(["-outform", "DER"]),
    )?;
    if digest(&key)? != signer {
        return Err("Rescue signer differs from the policy".into());
    }
    let manifest = inputs.join("manifest.bytes");
    output(
        command("openssl")
            .args(["dgst", "-sha256", "-verify"])
            .arg(public_key)
            .args([
                "-sigopt",
                "rsa_padding_mode:pss",
                "-sigopt",
                "rsa_pss_saltlen:32",
                "-sigopt",
                "rsa_mgf1_md:sha256",
                "-signature",
            ])
            .arg(inputs.join("manifest.sig"))
            .arg(&manifest),
    )?;
    let bytes = fs::read(manifest)?;
    let json = bytes
        .strip_prefix(b"UKE-AXION-RESCUE-v1\n")
        .ok_or("Invalid rescue signature domain")?;
    let mut jq = command("jq");
    jq.args([
        "-e",
        "--arg",
        "cohort",
        cohort,
        "--arg",
        "release",
        release,
        "--arg",
        "source",
        commit,
        r#".schema_version == 1 and .platform == "xiaomi,uke" and .cohort_id == $cohort and
        .kernel_release == $release and .kernel_source_commit == $source"#,
    ]);
    pipe(jq, json)?;
    Ok(())
}

fn verify_runtime(root: &Path, inputs: &Path) -> Result<()> {
    for directory in ["usr/bin", "usr/lib", "usr/libexec"] {
        let directory = root.join(directory);
        if !directory.is_dir() || fs::canonicalize(&directory)? != directory {
            return Err("Unexpected staged runtime directory".into());
        }
    }
    let loader = fs::canonicalize(root.join("lib/ld-linux-aarch64.so.1"))?;
    let lpdump = root.join("usr/bin/lpdump");
    let metadata = fs::symlink_metadata(&lpdump)?;
    if !loader.is_file()
        || !loader.starts_with(root.join("usr/lib"))
        || !metadata.is_file()
        || metadata.permissions().mode() & 0o111 == 0
    {
        return Err("Missing staged loader or lpdump executable".into());
    }
    let programs = [
        inputs.join("axion-rescue-init"),
        inputs.join("switch_root"),
        lpdump,
        loader,
    ];
    for program in &programs {
        let header = output(command("readelf").arg("-hW").arg(program))?;
        let header = std::str::from_utf8(&header)?;
        for (field, expected) in [
            ("Class:", "ELF64"),
            ("Data:", "little endian"),
            ("Machine:", "AArch64"),
        ] {
            if !header.lines().any(|line| {
                line.trim_start()
                    .strip_prefix(field)
                    .is_some_and(|value| value.trim().ends_with(expected))
            }) {
                return Err(format!("Unexpected rescue ELF format: {}", program.display()).into());
            }
        }
    }
    for program in &programs[..2] {
        let header = output(command("readelf").arg("-lW").arg(program))?;
        if std::str::from_utf8(&header)?
            .lines()
            .filter(|line| {
                line.ends_with("[Requesting program interpreter: /lib/ld-linux-aarch64.so.1]")
            })
            .count()
            != 1
        {
            return Err("Unexpected rescue runtime interpreter".into());
        }
    }
    let libraries = [root.join("usr/lib64"), root.join("usr/lib")];
    let mut queue = VecDeque::from(programs);
    let mut checked = BTreeSet::new();
    while let Some(program) = queue.pop_front() {
        let dynamic = output(command("readelf").args(["-dW", "--"]).arg(program))?;
        for line in std::str::from_utf8(&dynamic)?
            .lines()
            .filter(|line| line.contains("(NEEDED)"))
        {
            let Some(soname) = line
                .split_once('[')
                .and_then(|(_, file)| file.strip_suffix(']'))
            else {
                continue;
            };
            if soname.is_empty()
                || !soname
                    .bytes()
                    .all(|byte| byte.is_ascii_alphanumeric() || b"_.+-".contains(&byte))
            {
                return Err("Invalid rescue dependency name".into());
            }
            if checked.insert(soname.to_string()) {
                let location = libraries
                    .iter()
                    .find_map(|directory| fs::canonicalize(directory.join(soname)).ok())
                    .ok_or_else(|| format!("Missing recovery library {soname}"))?;
                if !location.is_file()
                    || !libraries
                        .iter()
                        .any(|directory| location.starts_with(directory))
                {
                    return Err(format!("Recovery library escapes staging: {soname}").into());
                }
                queue.push_back(location);
            }
        }
    }
    Ok(())
}

fn stage(
    root: PathBuf,
    inputs: PathBuf,
    expected: &str,
    release: &str,
    commit: &str,
) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let inputs = fs::canonicalize(inputs)?;
    if root == Path::new("/")
        || !root.is_dir()
        || !inputs.is_dir()
        || inputs.starts_with(&root)
        || !hex(expected, 64)
        || !hex(commit, 40)
    {
        return Err("Unexpected rescue staging inputs".into());
    }
    let (version, revision) = release.split_once('-').ok_or("Invalid kernel release")?;
    let fields: Vec<_> = version.split('.').collect();
    let revision = revision
        .strip_suffix("-unstable")
        .ok_or("Invalid kernel release")?;
    if fields.len() != 3
        || fields[0].starts_with('0')
        || revision.starts_with('0')
        || fields
            .iter()
            .chain([&revision])
            .any(|part| part.is_empty() || !part.bytes().all(|byte| byte.is_ascii_digit()))
    {
        return Err("Invalid kernel release".into());
    }
    validate_enrollment(&inputs, expected, release, commit)?;
    verify_runtime(&root, &inputs)?;
    let enrollment = root.join("usr/lib/uke-axion-rescue");
    for path in [
        enrollment.clone(),
        root.join(DESTINATIONS[0]),
        root.join(DESTINATIONS[1]),
    ] {
        if fs::symlink_metadata(path).is_ok() {
            return Err("Rescue destination already exists".into());
        }
    }
    if !command("mkdir")
        .args(["-m0755", "--"])
        .arg(enrollment)
        .status()?
        .success()
    {
        return Err("Could not create the rescue enrollment directory".into());
    }
    for (index, ((file, _), destination)) in FILES.iter().zip(DESTINATIONS).enumerate() {
        let mode = if index < 2 { "-m0755" } else { "-m0444" };
        if !command("install")
            .args([mode, "--"])
            .arg(inputs.join(file))
            .arg(root.join(destination))
            .status()?
            .success()
        {
            return Err(format!("Could not install rescue input {file}").into());
        }
    }
    if digest(inventory(&root, &DESTINATIONS)?.as_bytes())? != expected {
        return Err("Staged rescue bytes do not match the audited inputs".into());
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [root, inputs, digest, release, commit] = args.as_slice() else {
        eprintln!("Usage: stage-rescue-runtime STAGED_FEDORA_ROOT INPUT_DIR INVENTORY_SHA256 RELEASE KERNEL_SOURCE_COMMIT");
        return ExitCode::from(2);
    };
    let result = match (digest.to_str(), release.to_str(), commit.to_str()) {
        (Some(digest), Some(release), Some(commit)) => {
            stage(root.into(), inputs.into(), digest, release, commit)
        }
        _ => Err("Invalid encoding in rescue metadata".into()),
    };
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
