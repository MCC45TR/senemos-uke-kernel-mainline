// SPDX-License-Identifier: GPL-2.0-only
use std::collections::BTreeSet;
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::io::Write;
use std::os::unix::ffi::OsStringExt;
use std::os::unix::fs::{symlink, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

const PACKAGE: &str = "senemos-uke-linux-kernel-mainline";
const PROJECT: &str = "uke-linux-unstable";
const CHROOT: &str = "fedora-rawhide-aarch64";
const API: &str = "https://copr.fedorainfracloud.org/api_3";
const REPO: &str = "https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable";
const KEY: &str = "2204a661ea630a5303500085538797e72a3e4eca";
const NEW_SOURCE: &str = "uke-rtc-counter-boot73546.tar.xz";

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn command(program: impl AsRef<OsStr>) -> Command {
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

fn output(process: &mut Command) -> Result<Vec<u8>> {
    let result = process.output()?;
    if !result.status.success() {
        let message = String::from_utf8_lossy(&result.stderr);
        return Err(format!(
            "{} failed: {} {}",
            process.get_program().to_string_lossy(),
            result.status,
            message.trim_end()
        )
        .into());
    }
    Ok(result.stdout)
}

fn pipe_input(process: &mut Command, input: &[u8]) -> Result<Vec<u8>> {
    let mut child = process
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    let mut stdin = child.stdin.take().ok_or("Missing command input")?;
    let sent = stdin.write_all(input);
    drop(stdin);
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

fn text(bytes: Vec<u8>) -> Result<String> {
    Ok(String::from_utf8(bytes)?.trim_end_matches('\n').into())
}

fn os_path(bytes: Vec<u8>) -> Result<PathBuf> {
    let path = bytes.strip_suffix(b"\n").ok_or("Malformed path output")?;
    Ok(PathBuf::from(OsString::from_vec(path.to_vec())))
}

fn curl() -> Command {
    let mut download = command("curl");
    download.args(["-qfsSL", "--proto", "=https"]);
    download
}

struct Parent {
    build: String,
    filename: String,
    sha256: String,
    result_url: String,
}

impl Parent {
    fn read(recipe: &Path) -> Result<Self> {
        let record = text(output(command("jq").args(["-er", "--arg", "package", PACKAGE, r#"
            select(.parent_build|type=="number" and .==floor and .>=1) |
            select(.parent_sha256|test("^[a-f0-9]{64}$")) |
            select(.parent_filename|test("^"+$package+"-[0-9][0-9.]*-[0-9]+[.]fc[0-9]+[.]src[.]rpm$")) |
            [.parent_build,.parent_filename,.parent_sha256]|@tsv
        "#]).arg(recipe.join("release-plan.json")))?)?;
        let fields: Vec<_> = record.split('\t').collect();
        let [build, filename, sha256] = fields.as_slice() else {
            return Err("Invalid signed parent plan".into());
        };
        if !build.bytes().all(|byte| byte.is_ascii_digit()) {
            return Err("Invalid COPR job ID".into());
        }
        let job = output(curl().args(["--max-time", "20"]).arg(format!(
            "{API}/build-chroot?build_id={build}&chrootname={CHROOT}"
        )))?;
        let prefix = format!("{REPO}/{CHROOT}/{build}-{PACKAGE}/");
        let result_url = text(pipe_input(
            command("jq").args([
                "-er",
                "--arg",
                "prefix",
                &prefix,
                r#"select(.state=="succeeded" and .result_url==$prefix).result_url"#,
            ]),
            &job,
        )?)?;
        if result_url != prefix {
            return Err("Unexpected COPR result location".into());
        }
        Ok(Self {
            build: (*build).into(),
            filename: (*filename).into(),
            sha256: (*sha256).into(),
            result_url,
        })
    }

    fn unpack(&self, work: &Path) -> Result<(String, String)> {
        let key = work.join("key.gpg");
        let trust = work.join("trust");
        run(curl()
            .args([
                "--retry",
                "2",
                "--max-time",
                "30",
                "--max-filesize",
                "16384",
            ])
            .arg(format!("{REPO}/pubkey.gpg"))
            .arg("-o")
            .arg(&key))?;
        let fingerprints = text(output(
            command("gpg")
                .args(["--batch", "--with-colons", "--show-keys"])
                .arg(&key),
        )?)?;
        let fingerprint = fingerprints
            .lines()
            .find(|line| line.starts_with("fpr:"))
            .and_then(|line| line.split(':').nth(9));
        if !fingerprint.is_some_and(|fingerprint| fingerprint.eq_ignore_ascii_case(KEY)) {
            return Err("The COPR key fingerprint does not match the pinned signer".into());
        }
        run(command("rpmkeys")
            .arg("--dbpath")
            .arg(&trust)
            .arg("--import")
            .arg(&key))?;
        let path = if let Some(path) =
            env::var_os("UKE_COPR_PARENT_SRPM").filter(|path| !path.is_empty())
        {
            fs::canonicalize(path)?
        } else {
            let path = work.join(&self.filename);
            run(curl()
                .args([
                    "--retry",
                    "2",
                    "--max-time",
                    "240",
                    "--max-filesize",
                    "190000000",
                ])
                .arg(format!("{}{}", self.result_url, self.filename))
                .arg("-o")
                .arg(&path))?;
            path
        };
        let hash = text(output(command("sha256sum").stdin(File::open(&path)?))?)?;
        if hash.split_ascii_whitespace().next() != Some(self.sha256.as_str()) {
            return Err("The signed parent SRPM does not match the pinned digest".into());
        }
        let signatures = text(output(
            command("rpmkeys")
                .arg("--dbpath")
                .arg(&trust)
                .args(["--checksig", "-v"])
                .arg(&path),
        )?)?;
        if signatures
            .lines()
            .filter(|line| line.contains(&format!("key fingerprint: {KEY}: OK")))
            .count()
            != 2
            || ["NOKEY", "BAD", "NOT OK"]
                .iter()
                .any(|marker| signatures.contains(marker))
        {
            return Err("Unexpected parent SRPM signature result".into());
        }
        let metadata = text(output(
            command("rpm")
                .arg("-qp")
                .arg("--dbpath")
                .arg(&trust)
                .args(["--qf", "%{NAME} %{VERSION} %{RELEASE}\n"])
                .arg(&path),
        )?)?;
        let fields: Vec<_> = metadata.split_ascii_whitespace().collect();
        let [name, version, release] = fields.as_slice() else {
            return Err("Unexpected parent SRPM header".into());
        };
        if *name != PACKAGE || self.filename != format!("{name}-{version}-{release}.src.rpm") {
            return Err("Parent SRPM header differs from the plan".into());
        }
        let mut parent = command("rpm2cpio")
            .arg(&path)
            .stdout(Stdio::piped())
            .spawn()?;
        let extract = run(command("cpio")
            .current_dir(work.join("SOURCES"))
            .args(["-id", "--quiet", "--no-absolute-filenames"])
            .stdin(parent.stdout.take().ok_or("Missing RPM payload")?));
        let parent_status = parent.wait()?;
        extract?;
        if !parent_status.success() {
            return Err("Could not extract the complete RPM payload".into());
        }
        Ok(((*version).into(), (*release).into()))
    }
}

fn patch_recipe(root: &Path, recipe: &Path, work: &Path, build: &str) -> Result<PathBuf> {
    let inputs = recipe.join("inputs");
    let sources = work.join("SOURCES");
    run(command("sha256sum").current_dir(&inputs).args([
        "-c",
        "--strict",
        "--quiet",
        "SHA256SUMS",
    ]))?;
    let name = format!("{PACKAGE}.spec");
    let spec = work.join("SPECS").join(&name);
    fs::rename(sources.join(&name), &spec)?;
    for flags in [
        &["apply", "--check", "--whitespace=error"][..],
        &["apply", "--whitespace=error"],
    ] {
        run(command("git")
            .current_dir(work)
            .args(flags)
            .arg(inputs.join("parent.patch")))?;
    }
    run(command("cmp").arg("--").arg(&spec).arg(recipe.join(&name)))?;
    let contents = fs::read_to_string(&spec)?;
    let parent_marker = format!("%global normal_parent_copr {build}");
    if contents
        .lines()
        .filter(|line| valid_macro(line, "normal_parent_copr"))
        .count()
        != 1
        || !contents.lines().any(|line| line == parent_marker)
    {
        return Err("The RPM recipe does not pin the signed parent build".into());
    }
    let digest = text(output(
        command("sha256sum").stdin(File::open(sources.join("normal-merged-contract.sh"))?),
    )?)?;
    let hash = digest
        .split_ascii_whitespace()
        .next()
        .ok_or("Missing merged-contract digest")?;
    let gate = format!("    {hash} %{{SOURCE398}} | sha256sum -c --strict --quiet -");
    if !contents.lines().any(|line| line == gate) {
        return Err("Merged-package gate digest does not match Source398 in the spec.".into());
    }
    run(command("install")
        .args(["-m644", "--"])
        .arg(inputs.join(NEW_SOURCE))
        .arg(&sources))?;
    let layout_sources = work.join("layout-sources");
    fs::create_dir(&layout_sources)?;
    let layout = fs::read_to_string(root.join("kernel/source-layout.tsv"))?;
    let names: BTreeSet<_> = layout
        .lines()
        .map(|line| line.split('\t').nth(2).ok_or("Invalid source layout row"))
        .collect::<std::result::Result<_, _>>()?;
    for name in names {
        let mut original = sources.join(name);
        if !original.exists()
            && matches!(
                name,
                "uke-camera-discovery-736.tar.xz" | "uke-camera-streams-736.tar.xz"
            )
        {
            original = inputs.join(name);
        }
        if !original.is_file() {
            return Err(format!("Missing layout source {name}").into());
        }
        symlink(original, layout_sources.join(name))?;
    }
    run(command(root.join("build/host/check-source-layout"))
        .arg(root)
        .arg(layout_sources))?;
    Ok(spec)
}

fn valid_macro(line: &str, name: &str) -> bool {
    let prefix = format!("%global {name} ");
    line.strip_prefix(&prefix).is_some_and(|value| {
        !value.is_empty()
            && !value.starts_with('0')
            && value.bytes().all(|byte| byte.is_ascii_digit())
    })
}

fn resolve_release(
    root: &Path,
    work: &Path,
    spec: &Path,
    parent_version: &str,
    parent_release: &str,
) -> Result<(String, String, String)> {
    let version_info = text(output(
        command(root.join("build/host/normal-kernel-release"))
            .arg(
                work.join("SOURCES")
                    .join(format!("linux-{parent_version}.tar.xz")),
            )
            .args([parent_version, parent_release]),
    )?)?;
    let fields: Vec<_> = version_info.split('\t').collect();
    let [version, revision, release] = fields.as_slice() else {
        return Err("Malformed release helper result".into());
    };
    if *version != parent_version || *release != format!("{version}-{revision}") {
        return Err("Invalid projected RPM release".into());
    }
    let original = fs::read_to_string(spec)?;
    if original
        .lines()
        .filter(|line| valid_macro(line, "normal_rpm_release"))
        .count()
        != 1
    {
        return Err("Missing or repeated normal RPM revision".into());
    }
    let mut updated = String::new();
    for line in original.split_inclusive('\n') {
        if line.starts_with("%global normal_rpm_release ") {
            updated.push_str(&format!("%global normal_rpm_release {revision}\n"));
        } else {
            updated.push_str(line);
        }
    }
    fs::write(spec, updated)?;
    if text(output(
        command("rpmspec")
            .args([
                "--target",
                "aarch64",
                "-q",
                "--srpm",
                "--qf",
                "%{VERSION}\n",
            ])
            .arg(spec),
    )?)? != *version
    {
        return Err("The RPM recipe changed the upstream kernel version".into());
    }
    let rendered = text(output(
        command("rpmspec")
            .args(["--target", "aarch64", "-P"])
            .arg(spec),
    )?)?;
    let provides = format!("Provides: kernel-uname-r({release})");
    if !rendered.lines().any(|line| line == provides) {
        return Err("The RPM recipe does not provide the expected kernel ABI".into());
    }
    Ok(((*version).into(), (*revision).into(), (*release).into()))
}

fn build(root: &Path, target: &OsStr) -> Result<()> {
    let root = fs::canonicalize(root)?;
    let recipe = root.join("packaging/rpm/kernel");
    let target = if target == "--verify-sources" {
        None
    } else {
        Some(os_path(output(
            command("realpath").args(["-m", "--"]).arg(target),
        )?)?)
    };
    let parent = Parent::read(&recipe)?;
    let work = Scratch(os_path(output(command("mktemp").arg("-d"))?)?);
    for name in [
        "BUILD",
        "BUILDROOT",
        "RPMS",
        "SOURCES",
        "SPECS",
        "SRPMS",
        "trust",
    ] {
        let dir = work.0.join(name);
        fs::create_dir(&dir)?;
        fs::set_permissions(&dir, fs::Permissions::from_mode(0o700))?;
    }
    let (parent_version, parent_release) = parent.unpack(&work.0)?;
    let spec = patch_recipe(&root, &recipe, &work.0, &parent.build)?;
    let (version, revision, release) =
        resolve_release(&root, &work.0, &spec, &parent_version, &parent_release)?;
    let Some(target) = target else {
        println!("Verified Linux {version}, normal release {revision} and ABI {release} from signed parent {}.", parent.build);
        return Ok(());
    };
    let history = output(curl().args(["--max-time", "20"]).arg(format!(
        "{API}/build/list?ownername=mcc45tr&projectname={PROJECT}&packagename={PACKAGE}&limit=30"
    )))?;
    pipe_input(command("jq").args(["-e", "--arg", "release", &release, "--arg", "build", &parent.build, r#"
        (.items|type=="array") and any(.items[]; ((.id|tostring)==$build and .state=="succeeded")) and
        (any(.items[]; .source_package.version==$release and .state=="succeeded")|not)
    "#]), &history)?;
    let mut topdir = OsString::from("_topdir ");
    topdir.push(&work.0);
    run(command("rpmbuild")
        .args(["-bs", "--define"])
        .arg(topdir)
        .arg(&spec))?;
    let rpm_release = text(output(
        command("rpmspec")
            .args(["-q", "--srpm", "--qf", "%{RELEASE}"])
            .arg(spec),
    )?)?;
    fs::create_dir_all(&target)?;
    run(command("install")
        .args(["-m644", "--"])
        .arg(
            work.0
                .join("SRPMS")
                .join(format!("{PACKAGE}-{version}-{rpm_release}.src.rpm")),
        )
        .arg(target))?;
    println!("Prepared Linux {version}, normal release {revision}, ABI {release}.");
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [root, target] = args.as_slice() else {
        return ExitCode::FAILURE;
    };
    match build(Path::new(root), target) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
