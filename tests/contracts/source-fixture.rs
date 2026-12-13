// SPDX-License-Identifier: GPL-2.0-only
use std::env;
use std::ffi::OsString;
use std::fs;
use std::io;
use std::os::unix::ffi::OsStringExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

struct Scratch(PathBuf);

impl Scratch {
    fn create() -> Result<Self> {
        let output = Command::new("mktemp").arg("-d").output()?;
        if !output.status.success() {
            return Err("Could not create the fixture directory".into());
        }
        let name = output
            .stdout
            .strip_suffix(b"\n")
            .ok_or("Invalid fixture directory")?;
        Ok(Self(PathBuf::from(OsString::from_vec(name.to_vec()))))
    }
}

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn run(mut child: Command) -> Result<()> {
    let status = child.env("LC_ALL", "C").status()?;
    if !status.success() {
        return Err(format!("{} failed: {status}", child.get_program().to_string_lossy()).into());
    }
    Ok(())
}

fn compiler(variable: &str, default: &str) -> Command {
    Command::new(
        env::var_os(variable)
            .filter(|name| !name.is_empty())
            .unwrap_or_else(|| default.into()),
    )
}

fn range<'a>(
    input: &'a str,
    start: impl Fn(&str) -> bool,
    end: impl Fn(&str) -> bool,
) -> impl Iterator<Item = &'a str> {
    input
        .split_terminator('\n')
        .skip_while(move |line| !start(line))
        .scan(false, move |finished, line| {
            if *finished {
                return None;
            }
            *finished = end(line);
            Some(line)
        })
}

fn write_lines<'a>(file: &Path, lines: impl Iterator<Item = &'a str>) -> io::Result<()> {
    use std::io::Write;
    let mut output = fs::File::create(file)?;
    for line in lines {
        writeln!(output, "{line}")?;
    }
    Ok(())
}

fn check_capture_start(source: &Path, fixture: &Path) -> Result<()> {
    let work = Scratch::create()?;
    let source = fs::read_to_string(source)?;
    for name in [
        "q6apm_pcm_capture_start_work",
        "event_handler",
        "q6apm_dai_trigger",
        "q6apm_pcm_period_quiesce",
    ] {
        let marker = format!(" {name}(");
        let lines = range(
            &source,
            |line| line.starts_with("static ") && line.contains(&marker),
            |line| line.starts_with('}'),
        );
        let file = work.0.join(format!("{name}.inc"));
        write_lines(&file, lines)?;
        if fs::metadata(file)?.len() == 0 {
            return Err(format!("Could not extract {name}").into());
        }
    }
    let reads = work.0.join("q6apm_prepare_reads.inc");
    write_lines(
        &reads,
        range(
            &source,
            |line| line == "\tif (substream->stream == SNDRV_PCM_STREAM_CAPTURE &&",
            |line| line.starts_with("\t}"),
        ),
    )?;
    if fs::metadata(reads)?.len() == 0 {
        return Err("Could not extract the capture preparation reads".into());
    }
    let mut cc = compiler("CC", "gcc");
    let test = work.0.join("capture-test");
    cc.args([
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-parameter",
        "-I",
    ])
    .arg(&work.0)
    .arg(fixture)
    .arg("-o")
    .arg(&test);
    run(cc)?;
    run(Command::new(test))?;
    println!("Eight PCM capture lifecycle cases passed.");
    Ok(())
}

fn sanitized_fixture(fixture: &Path, work: &Path) -> Result<()> {
    let mut cc = compiler("CC", "cc");
    let test = work.join("fixture");
    cc.args([
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-O2",
        "-fsanitize=undefined",
        "-fno-sanitize-recover=all",
        "-I",
    ])
    .arg(work)
    .arg("-o")
    .arg(&test)
    .arg(fixture);
    run(cc)?;
    let mut child = Command::new("prlimit");
    child.args(["--core=0", "--"]).arg(test);
    run(child)
}

fn check_exposure_timing(tree: &Path, fixture: &Path) -> Result<()> {
    let work = Scratch::create()?;
    let driver =
        fs::read_to_string(tree.join("drivers/media/platform/qcom/camss/camss-csid-gen3.c"))?;
    let mut record = false;
    let lines = driver.split_terminator('\n').filter(|line| {
        if line.starts_with("static u64 csid_7675_tick(")
            || line.starts_with("static void csid_7675_trace_ipp_done(")
        {
            record = true;
        }
        let emit = record
            || ["SOF", "EOF", "FRAME_ID"]
                .iter()
                .any(|suffix| line.starts_with(&format!("#define CSID_860_IPP_{suffix}")));
        if record && line.starts_with('}') {
            record = false;
        }
        emit
    });
    write_lines(&work.0.join("fixture-driver.inc"), lines)?;
    sanitized_fixture(fixture, &work.0)
}

fn check_waveform(assets: &Path, tree: &Path) -> Result<()> {
    let work = Scratch::create()?;
    let source = fs::canonicalize(tree)?.join("drivers/iio/common/uke-ssc");
    let input = fs::read_to_string(source.join("uke-ssc-iio.c"))?;
    write_lines(
        &work.0.join("waveform-scan.inc"),
        range(
            &input,
            |line| line.starts_with("union ssc_flicker_wave_scan {"),
            |line| line.starts_with("};"),
        ),
    )?;
    write_lines(
        &work.0.join("waveform-publish.inc"),
        range(
            &input,
            |line| line.starts_with("static void ssc_publish_flicker_wave("),
            |line| line.starts_with('}'),
        ),
    )?;
    for fixture in ["parser-fixture", "waveform-publish"] {
        let mut cc = compiler("HOSTCC", "cc");
        let executable = work.0.join(fixture);
        cc.args(["-Wall", "-Wextra", "-Werror", "-std=gnu11", "-O2", "-I"])
            .arg(assets.join("tests/include"))
            .arg("-I")
            .arg(&work.0)
            .arg("-I")
            .arg(&source)
            .arg(source.join("uke-ssc-protocol.c"))
            .arg(assets.join("tests").join(format!("{fixture}.c")))
            .arg("-o")
            .arg(&executable);
        run(cc)?;
        run(Command::new(executable))?;
    }
    Ok(())
}

fn check_dfs(assets: &Path, tree: &Path) -> Result<()> {
    let work = Scratch::create()?;
    let file = fs::read_to_string(tree.join("drivers/clk/qcom/clk-rcg2.c"))?;
    let mut emit = false;
    let mut lines = Vec::new();
    for line in file.split_terminator('\n') {
        let macro_line = line.strip_prefix("#define ").is_some_and(|body| {
            [
                "CFG_SRC_SEL_MASK",
                "CFG_SRC_SEL_SHIFT",
                "CFG_MODE_MASK",
                "CFG_MODE_SHIFT",
                "MAX_PERF_LEVEL",
                "SE_CMD_DFSR_OFFSET",
                "SE_PERF_DFSR(",
                "SE_PERF_M_DFSR(",
                "SE_PERF_N_DFSR(",
            ]
            .iter()
            .any(|name| body.starts_with(name))
        });
        if macro_line {
            lines.push(line);
        }
        if line.starts_with("static int clk_rcg2_dfs_populate_freq(") {
            emit = true;
        }
        if line.starts_with("static int clk_rcg2_dfs_determine_rate(")
            || line.starts_with("static const struct clk_ops clk_rcg2_dfs_ops")
        {
            emit = false;
        }
        if line.starts_with("clk_rcg2_dfs_recalc_rate(") {
            lines.push("static unsigned long");
            emit = true;
        }
        if emit {
            lines.push(line);
        }
    }
    write_lines(&work.0.join("dfs.inc"), lines.into_iter())?;
    let mut cc = compiler("CC", "cc");
    let test = work.0.join("check-dfs");
    cc.args(["-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-I"])
        .arg(&work.0)
        .arg(assets.join("check-dfs.c"))
        .arg("-o")
        .arg(&test);
    run(cc)?;
    run(Command::new(test))
}

fn drm_fixtures(assets: &Path, output: &Path, fixture: &str) -> Result<()> {
    for compiler in ["gcc", "clang"] {
        let executable = output.join(format!("test-{compiler}"));
        let mut cc = Command::new(compiler);
        cc.args([
            "-std=gnu11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fsanitize=undefined",
            "-fno-sanitize-recover=undefined",
            "-I",
        ])
        .arg(output)
        .arg(assets.join(fixture))
        .arg("-o")
        .arg(&executable);
        run(cc)?;
        run(Command::new(executable))?;
    }
    Ok(())
}

fn check_last_put(assets: &Path, source: &Path, output: &Path) -> Result<()> {
    let source = fs::read_to_string(source)?;
    fs::create_dir_all(output)?;
    let mut emit = false;
    let lines = source.split_terminator('\n').filter(|line| {
        if line.starts_with("void msm_gem_vma_get(") || line.starts_with("void msm_gem_vma_put(") {
            emit = true;
        }
        let record = emit;
        if line.starts_with('}') {
            emit = false;
        }
        record
    });
    write_lines(&output.join("vma-put.inc"), lines)?;
    drm_fixtures(assets, output, "test-last-put.c")
}

fn check_retention(assets: &Path, framebuffer: &Path, encoder: &Path, output: &Path) -> Result<()> {
    let framebuffer = fs::read_to_string(framebuffer)?;
    let encoder = fs::read_to_string(encoder)?;
    fs::create_dir_all(output)?;
    let mut emit = false;
    let lines = framebuffer.split_terminator('\n').filter(|line| {
        if line.starts_with("#define UKE_SCANOUT_VMA_LIMIT ")
            || line.starts_with("static void msm_framebuffer_unpin_planes(")
        {
            emit = true;
        }
        if line.starts_with("static const struct drm_framebuffer_funcs ")
            || line.starts_with("uint32_t msm_framebuffer_iova(")
        {
            emit = false;
        }
        emit
    });
    write_lines(&output.join("msm-fb-actual.inc"), lines)?;
    let mut emit = false;
    let lines = encoder.split_terminator('\n').filter(|line| {
        if line.starts_with("int dpu_encoder_prepare_wb_job(")
            || line.starts_with("void dpu_encoder_cleanup_wb_job(")
        {
            emit = true;
        }
        let record = emit;
        if line.starts_with('}') {
            emit = false;
        }
        record
    });
    write_lines(&output.join("dpu-wb-actual.inc"), lines)?;
    drm_fixtures(assets, output, "test-retention.c")
}

fn fixture(args: &[OsString]) -> Result<()> {
    let [name, assets, args @ ..] = args else {
        return Err("Missing fixture name and source directory".into());
    };
    let assets = Path::new(assets);
    match (name.to_str(), args) {
        (Some("capture-start"), [source, fixture]) => {
            check_capture_start(Path::new(source), Path::new(fixture))
        }
        (Some("exposure-timing"), [tree, fixture]) => {
            check_exposure_timing(Path::new(tree), Path::new(fixture))
        }
        (Some("waveform"), [tree]) => check_waveform(assets, Path::new(tree)),
        (Some("dfs"), [tree]) => check_dfs(assets, Path::new(tree)),
        (Some("last-put"), [source, output]) => {
            check_last_put(assets, Path::new(source), Path::new(output))
        }
        (Some("retention"), [framebuffer, encoder, output]) => check_retention(
            assets,
            Path::new(framebuffer),
            Path::new(encoder),
            Path::new(output),
        ),
        _ => Err("Unexpected source fixture parameters".into()),
    }
}

fn main() -> ExitCode {
    match fixture(&env::args_os().skip(1).collect::<Vec<_>>()) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
