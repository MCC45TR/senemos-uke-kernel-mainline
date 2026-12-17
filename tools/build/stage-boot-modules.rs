// SPDX-License-Identifier: MIT
use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File};
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, Stdio};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const DM: [&str; 3] = [
    "kernel/drivers/md/dm-mod.ko.zst",
    "kernel/drivers/md/dm-bufio.ko.zst",
    "kernel/drivers/md/dm-verity.ko.zst",
];
const UFS: [&str; 3] = [
    "kernel/drivers/phy/qualcomm/phy-qcom-qmp-ufs.ko.zst",
    "kernel/drivers/soc/qcom/qcom_ice.ko.zst",
    "kernel/drivers/ufs/host/ufs-qcom.ko.zst",
];

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn command(program: &str) -> Command {
    let mut command = Command::new(program);
    command.env("LC_ALL", "C");
    command
}

fn check(command: &mut Command) -> Result<()> {
    let status = command.status()?;
    if !status.success() {
        return Err(format!(
            "{} failed: {status}",
            command.get_program().to_string_lossy()
        )
        .into());
    }
    Ok(())
}

fn output(command: &mut Command) -> Result<Vec<u8>> {
    let result = command.output()?;
    if !result.status.success() {
        return Err(format!(
            "{} failed: {} {}",
            command.get_program().to_string_lossy(),
            result.status,
            String::from_utf8_lossy(&result.stderr).trim_end()
        )
        .into());
    }
    Ok(result.stdout)
}

fn path_output(command: &mut Command) -> Result<PathBuf> {
    let value = output(command)?;
    let value = value.strip_suffix(b"\n").ok_or("Malformed path output")?;
    Ok(PathBuf::from(OsString::from_vec(value.to_vec())))
}

fn scratch(path: &Path, suffix: &str) -> Result<Scratch> {
    let mut pattern = path.as_os_str().to_owned();
    pattern.push(suffix);
    Ok(Scratch(path_output(
        command("mktemp").arg("-d").arg(pattern),
    )?))
}

fn sha(path: &Path) -> Result<String> {
    let value = output(command("sha256sum").stdin(File::open(path)?))?;
    let hash = value.get(..64).ok_or("Missing SHA-256 digest")?;
    if !hash.iter().all(u8::is_ascii_hexdigit) {
        return Err("Invalid SHA-256 digest".into());
    }
    Ok(std::str::from_utf8(hash)?.into())
}

fn raw(path: &str) -> &str {
    path.strip_suffix(".zst").unwrap_or(path)
}

fn valid_module(path: &str) -> bool {
    let Some(name) = path
        .strip_prefix("kernel/")
        .and_then(|part| part.strip_suffix(".ko.zst"))
    else {
        return false;
    };
    path.len() <= 240
        && name.split('/').all(|part| {
            !part.is_empty()
                && part
                    .bytes()
                    .all(|byte| byte.is_ascii_alphanumeric() || b"_+-".contains(&byte))
        })
}

fn read_selection(list: &Path) -> Result<Vec<String>> {
    let mut selected = Vec::new();
    for line in fs::read_to_string(list)?.lines() {
        let mut fields = line.split_ascii_whitespace();
        let Some(path) = fields.next() else { continue };
        if path.starts_with('#') {
            continue;
        }
        if fields.next().is_some()
            || !valid_module(path)
            || selected.iter().any(|name| name == path)
        {
            return Err(format!("Invalid or duplicate selected module: {path}").into());
        }
        selected.push(path.into());
    }
    if !(1..=64).contains(&selected.len()) {
        return Err("Unexpected first-stage module count".into());
    }
    Ok(selected)
}

fn list_metadata(source: &Path, target: &Path, selected: &[String]) -> Result<()> {
    let paths: BTreeSet<_> = selected.iter().map(String::as_str).collect();
    let mut found = BTreeSet::new();
    let depends = fs::read_to_string(source.join("modules.dep"))?;
    let mut selected_deps = String::new();
    for line in depends.lines() {
        let mut fields = line.split_ascii_whitespace();
        let Some(path) = fields
            .next()
            .map(|name| name.strip_suffix(':').unwrap_or(name))
        else {
            continue;
        };
        if !paths.contains(path) {
            continue;
        }
        if !found.insert(path) {
            return Err(format!("Duplicate module dependency entry: {path}").into());
        }
        selected_deps.push_str(raw(path));
        selected_deps.push(':');
        for dependency in fields {
            if !paths.contains(dependency) {
                return Err(
                    format!("Missing first-stage dependency {dependency} for {path}").into(),
                );
            }
            selected_deps.push(' ');
            selected_deps.push_str(raw(dependency));
        }
        selected_deps.push('\n');
    }
    if found != paths {
        return Err("Missing selected module entries in modules.dep".into());
    }
    fs::write(target.join("modules.dep"), selected_deps)?;
    fs::write(
        target.join("modules.load"),
        selected
            .iter()
            .map(|path| format!("{}\n", raw(path)))
            .collect::<String>(),
    )?;
    let names: BTreeSet<_> = selected
        .iter()
        .map(|path| {
            path.rsplit('/')
                .next()
                .unwrap_or(path)
                .trim_end_matches(".ko.zst")
                .replace('-', "_")
        })
        .collect();
    if names.len() != selected.len() {
        return Err("Two selected modules have the same module name".into());
    }
    // The released first-stage archive boots from modules.load and
    // modules.dep. Its AWK filename filters produced empty alias and
    // softdep files because the variable assignments occupy ARGV slots.
    // Keep those archive bytes and still require both producer inputs.
    for file in ["modules.alias", "modules.softdep"] {
        File::open(source.join(file))?;
    }
    for file in [
        "modules.alias",
        "modules.softdep",
        "modules.options",
        "modules.blocklist",
    ] {
        File::create(target.join(file))?;
    }
    Ok(())
}

fn write_digests(
    base: &Path,
    paths: impl Iterator<Item = String>,
    destination: &Path,
) -> Result<()> {
    let mut list = String::new();
    for path in paths {
        list.push_str(&format!("{}  {path}\n", sha(&base.join(&path))?));
    }
    fs::write(destination, list)?;
    Ok(())
}

fn install_modules(
    tree: &Path,
    checker: &Path,
    modules: &Path,
    inventory: &Path,
    certificate: &Path,
    release: &str,
    selected: &[String],
    target: &Path,
) -> Result<()> {
    if !tree.join("scripts/extract-module-sig.pl").is_file() {
        return Err("Missing upstream module-signature decoder".into());
    }
    let inventory = fs::read_to_string(inventory)?;
    for path in selected {
        let mut matches = inventory.lines().filter_map(|line| {
            let mut fields = line.split_ascii_whitespace();
            let digest = fields.next()?;
            (fields.next() == Some(path.as_str()) && fields.next().is_none()).then_some(digest)
        });
        let digest = matches
            .next()
            .ok_or("Missing checksum for selected module")?;
        let input = modules.join(path);
        if matches.next().is_some()
            || fs::canonicalize(&input)? != input
            || !fs::metadata(&input)?.is_file()
            || sha(&input)? != digest
        {
            return Err(format!("Unexpected module bytes or location: {path}").into());
        }
        let destination = target.join(raw(path));
        fs::create_dir_all(destination.parent().ok_or("Missing module directory")?)?;
        check(
            command("zstd")
                .args(["-q", "-d", "-c", "--"])
                .arg(input)
                .stdout(File::create(&destination)?),
        )?;
        let elf = output(command("readelf").arg("-hW").arg(&destination))?;
        if !std::str::from_utf8(&elf)?.lines().any(|line| {
            line.trim_start()
                .strip_prefix("Machine:")
                .is_some_and(|machine| machine.trim() == "AArch64")
        }) {
            return Err(format!("Expected an AArch64 module: {path}").into());
        }
        let vermagic = output(command("modinfo").args(["-F", "vermagic"]).arg(destination))?;
        if std::str::from_utf8(&vermagic)?
            .split_ascii_whitespace()
            .next()
            != Some(release)
        {
            return Err(format!("The module ABI does not match: {path}").into());
        }
    }
    check(
        command("bash")
            .arg(checker)
            .arg(tree)
            .arg(target)
            .arg(certificate),
    )
}

fn first_stage(args: &[OsString], wrapped_keys: bool) -> Result<()> {
    let [tree, checker, modules, inventory, certificate, manifest, load, output_path] = args else {
        return Err("Expected eight first-stage module arguments".into());
    };
    let tree = fs::canonicalize(tree)?;
    let checker = fs::canonicalize(checker)?;
    let modules = fs::canonicalize(modules)?;
    let inventory = fs::canonicalize(inventory)?;
    let certificate = fs::canonicalize(certificate)?;
    let manifest = fs::canonicalize(manifest)?;
    let output_path = path_output(command("realpath").args(["-m", "--"]).arg(output_path))?;
    if fs::symlink_metadata(&output_path).is_ok() {
        return Err("Output already exists".into());
    }
    let release = String::from_utf8(output(command("jq").args(["-er",
        r#"select(.schema_version == 1 and .architecture == "aarch64") | .release_id | select(test("^[0-9]+\\.[0-9]+\\.[0-9]+-[1-9][0-9]*-unstable$"))"#,
    ]).arg(&manifest))?)?;
    let release = release
        .strip_suffix('\n')
        .ok_or("Invalid release in manifest")?;
    if modules.file_name() != Some(OsStr::new(release)) {
        return Err("Module directory does not match the release".into());
    }
    for (key, path) in [
        ("module_inventory_sha256", &inventory),
        ("module_certificate_sha256", &certificate),
    ] {
        let expected = output(
            command("jq")
                .args([
                    "-er",
                    "--arg",
                    "field",
                    key,
                    r#".[$field] | select(test("^[0-9a-f]{64}$"))"#,
                ])
                .arg(&manifest),
        )?;
        if expected.strip_suffix(b"\n") != Some(sha(path)?.as_bytes()) {
            return Err(format!("Module manifest digest does not match: {key}").into());
        }
    }
    let selected = read_selection(Path::new(load))?;
    let work = scratch(&output_path, ".work.XXXXXXXX")?;
    let result = work.0.join("result");
    let ramdisk = result.join("ramdisk");
    let target = ramdisk.join("lib/modules").join(release);
    fs::create_dir_all(&target)?;
    list_metadata(&modules, &target, &selected)?;
    if wrapped_keys {
        // libmodprobe reads this directory independently of Fedora's
        // dracut configuration. The UFS driver probes ICE during load.
        let [_, ice, ufs] = UFS;
        let position = |name: &str| selected.iter().position(|path| path == name);
        if !matches!((position(ice), position(ufs)), (Some(i), Some(u)) if i < u) {
            return Err("Expected Qualcomm ICE before UFS in modules.load".into());
        }
        let deps = fs::read_to_string(target.join("modules.dep"))?;
        if !deps.lines().any(|line| {
            line.split_once(':').is_some_and(|(path, rest)| {
                path == raw(ufs) && rest.split_ascii_whitespace().any(|dep| dep == raw(ice))
            })
        }) {
            return Err("Missing UFS dependency on Qualcomm ICE".into());
        }
        fs::write(
            target.join("modules.options"),
            "options qcom_ice use_wrapped_keys=1\n",
        )?;
    }
    install_modules(
        &tree,
        &checker,
        &modules,
        &inventory,
        &certificate,
        release,
        &selected,
        &target,
    )?;
    let mut sorted = selected;
    sorted.sort();
    write_digests(
        &target,
        sorted.into_iter().map(|path| raw(&path).to_owned()),
        &result.join("modules.sha256"),
    )?;
    let files = output(
        command("find")
            .current_dir(&ramdisk)
            .args(["lib", "-type", "f", "-print0"]),
    )?;
    let mut files = files
        .split(|byte| *byte == 0)
        .filter(|path| !path.is_empty())
        .collect::<Vec<_>>();
    files.sort();
    let files = files
        .into_iter()
        .map(|path| std::str::from_utf8(path).map(str::to_owned))
        .collect::<std::result::Result<Vec<_>, _>>()?;
    write_digests(&ramdisk, files.into_iter(), &result.join("ramdisk.sha256"))?;
    move_directory(&result, &output_path)
}

fn move_directory(from: &Path, to: &Path) -> Result<()> {
    check(
        command("mv")
            .args(["-T", "--no-clobber", "--"])
            .arg(from)
            .arg(to),
    )?;
    if from.exists() {
        return Err("Output already exists".into());
    }
    Ok(())
}

fn rescue_modules(args: &[OsString]) -> Result<()> {
    let [root, tree, modules, inventory, certificate, release, mode @ ..] = args else {
        return Err("Missing staged rescue module arguments".into());
    };
    let axion = match mode {
        [] => false,
        [mode] if mode == "--axion-rescue" => true,
        _ => return Err("Unexpected staged rescue module arguments".into()),
    };
    let root = fs::canonicalize(root)?;
    let tree = fs::canonicalize(tree)?;
    let modules = fs::canonicalize(modules)?;
    let inventory = fs::canonicalize(inventory)?;
    let certificate = fs::canonicalize(certificate)?;
    let release = release.to_str().ok_or("Invalid supplied kernel release")?;
    if root == Path::new("/")
        || modules.file_name() != Some(OsStr::new(release))
        || release.contains('/')
    {
        return Err("Unexpected staged root or kernel release".into());
    }
    let target = root.join("usr/lib/modules").join(release);
    let md = target.join("kernel/drivers/md");
    if fs::canonicalize(&md)? != md || !target.join("modules.dep").is_file() {
        return Err("Missing staged device-mapper directory or dependencies".into());
    }
    let work = scratch(&root, ".rescue-modules.XXXXXXXX")?;
    let manifest = work.0.join("modules.json");
    let hashes = output(command("jq").args([
        "-n", "--arg", "release_id", release, "--arg", "module_inventory_sha256", &sha(&inventory)?,
        "--arg", "module_certificate_sha256", &sha(&certificate)?,
        r#"{schema_version:1, architecture:"aarch64", $release_id, $module_inventory_sha256, $module_certificate_sha256}"#,
    ]))?;
    fs::write(&manifest, hashes)?;
    let rescue = root.join("usr/lib/uke-axion-rescue");
    let mut selected = Vec::new();
    if axion {
        if path_output(command("realpath").args(["-m", "--"]).arg(&rescue))? != rescue
            || fs::symlink_metadata(rescue.join("modules")).is_ok()
        {
            return Err("Unexpected staged Axion rescue module directory".into());
        }
        selected.extend(UFS);
    }
    selected.extend(DM);
    let load = work.0.join("verify-load");
    fs::write(
        &load,
        selected
            .iter()
            .map(|path| format!("{path}\n"))
            .collect::<String>(),
    )?;
    let checker = tree.join("native-profile/tests/kernel-module-signatures-contract.sh");
    let verified = work.0.join("verified");
    first_stage(
        &[
            tree.into(),
            checker.into(),
            modules.clone().into(),
            inventory.into(),
            certificate.into(),
            manifest.into(),
            load.into(),
            verified.clone().into(),
        ],
        false,
    )?;
    let verified = verified.join("ramdisk/lib/modules").join(release);
    for path in DM {
        let mut unpack = command("zstd")
            .args(["-qdc", "--"])
            .arg(modules.join(path))
            .stdout(Stdio::piped())
            .spawn()?;
        let verified_module = check(
            command("cmp")
                .arg("-")
                .arg(verified.join(raw(path)))
                .stdin(unpack.stdout.take().ok_or("Missing decompressed module")?),
        );
        let status = unpack.wait()?;
        verified_module?;
        if !status.success() {
            return Err("Could not decompress a verified device-mapper module".into());
        }
        match fs::symlink_metadata(target.join(path)) {
            Ok(info) if info.is_file() => check(
                command("cmp")
                    .arg("--")
                    .arg(modules.join(path))
                    .arg(target.join(path)),
            )?,
            Ok(_) => return Err(format!("Unexpected installed module location: {path}").into()),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
            Err(error) => return Err(error.into()),
        }
    }
    for path in DM {
        if !target.join(path).exists() {
            check(
                command("install")
                    .args(["-m0644", "--"])
                    .arg(modules.join(path))
                    .arg(target.join(path)),
            )?;
        }
    }
    check(command("depmod").arg("-b").arg(&root).arg(release))?;
    let actual = output(
        command("modprobe")
            .args(["-C", "/dev/null", "-d"])
            .arg(&root)
            .args(["-S", release, "--show-depends", "dm_verity"]),
    )?;
    let prefix = format!("insmod {}/lib/modules/{release}/", root.display());
    if !std::str::from_utf8(&actual)?
        .lines()
        .map(|line| line.trim_end().strip_prefix(&prefix))
        .eq(DM.map(Some))
    {
        return Err("Unexpected device-mapper dependency order".into());
    }
    if axion {
        let positions: BTreeMap<_, _> = selected
            .iter()
            .enumerate()
            .map(|(index, path)| (raw(path), index))
            .collect();
        for line in fs::read_to_string(verified.join("modules.dep"))?.lines() {
            let (module, dependencies) = line
                .split_once(':')
                .ok_or("Invalid verified dependencies")?;
            for dependency in dependencies.split_ascii_whitespace() {
                if positions
                    .get(dependency)
                    .ok_or("Unknown verified dependency")?
                    >= positions.get(module).ok_or("Unknown verified module")?
                {
                    return Err("Dependencies do not precede their consumers".into());
                }
            }
        }
        fs::create_dir_all(&rescue)?;
        let stage = work.0.join("raw");
        fs::create_dir(&stage)?;
        for path in selected {
            let file = Path::new(raw(path));
            check(
                command("install")
                    .args(["-m0644", "--"])
                    .arg(verified.join(file))
                    .arg(stage.join(file.file_name().ok_or("Invalid selected filename")?)),
            )?;
        }
        move_directory(&stage, &rescue.join("modules"))?;
    }
    Ok(())
}

fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let result = match args.split_first() {
        Some((mode, args)) if mode == "first-stage" && args.len() == 8 => first_stage(args, false),
        Some((mode, args)) if mode == "first-stage-wrapped" && args.len() == 8 => {
            first_stage(args, true)
        }
        Some((mode, args))
            if mode == "rescue"
                && (args.len() == 6 || (args.len() == 7 && args[6] == "--axion-rescue")) =>
        {
            rescue_modules(args)
        }
        _ => {
            eprintln!("Usage: stage-boot-modules first-stage|first-stage-wrapped|rescue ARGS...");
            return ExitCode::from(2);
        }
    };
    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
