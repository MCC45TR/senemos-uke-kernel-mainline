# Local Uke kernel and boot packages

Use the workspace launcher as a regular user on a Fedora x86-64 PC.
It sources the host environment and calls `tools/build/pc-senemos.sh`
with the private workspace directory as its first argument.

```sh
./senemos-derle.sh --status
./senemos-derle.sh --prepare-production
./senemos-derle.sh --check-production
JOBS=20 ./senemos-derle.sh
./senemos-derle.sh --verify-production
```

The default uses the cumulative Fedora 46 ARM64 source RPM and independent
SHA-256 in the private settings. Use `--production /path/to/file.src.rpm SHA256`
for a different reviewed Linux 7.3.8 input. The check includes a disposable
dracut archive to catch host binaries before compilation. Both modes take
the same optional pair. Use trusted sources only. The builder runs the
packaging scripts and the recipe's host tests. It requires a compatible
native profile, module contract, boot recipe and deploy-control dependency.

For a [prepared tree](pc-arm64.md) use `--development`, `--image-only` or
`--rpm-only`. With no arguments, either SENEMOS_SOURCE or SENEMOS_CONFIG
selects that development flow. Explicit full builds reject those overrides.
Both local build paths set `KRUSTFLAGS` and `HOSTRUSTFLAGS` to
`-Dwarnings`. The production check compiles a clean Rust sample and
checks that a sample with an unused variable fails for each flag.
Repackaging an existing image does not recompile the kernel.

The full build uses the release in the SRPM. It never advances the local
development counter or a distribution release counter.

## Private build inputs

Use an owner-only `pc-production.env` (mode 0600) in the private workspace.
Set SRPM and SRPM_SHA256. Export the following absolute paths and digests.

* SENEMOS_ROOT_INPUTS points to the offline Fedora and project RPMs, their
  public keys and inputs.sha256. SENEMOS_ROOT_DIGEST pins that manifest.
  SENEMOS_ARM64_ROOT names the prepared worker root. The prepare command
  installs packages inside an unprivileged namespace when the root is
  absent. With an existing root it checks the manifest and database receipt.
  Preparation also builds a small, separate Linux 7.3.8 guest from the
  prepared development source under the private workspace. It is cached in
  test-guest beside the host SDK. No guest kernel enters a target RPM.
* SENEMOS_QEMU and SENEMOS_QEMU_SHA256 identify qemu-aarch64-static.
  Enable subordinate UIDs and GIDs, unprivileged user namespaces and
  per-user-namespace binfmt_misc. The worker uses its own mount, network
  and process namespaces. No host binfmt registration is needed.
* Set up the host LLVM 23.1.7, Rust with rustfmt, GCC 16, patchelf, headers and libraries
  before launching. SENEMOS_HOST_SDK supplies the extra development files,
  SENEMOS_COMPILER_RT the matching x86-64 compiler runtime. Install matching
  glibc-static for the PC or put its archives in `$SENEMOS_HOST_SDK/lib64`
  with SDK-relative paths in the libm linker script. The static dispatcher
  lets the ARM64 loader resolve initramfs dependencies. Use GNU coreutils
  with directory exchange, RPM signing tools, GnuPG, cpio, jq and util-linux.
* SENEMOS_VM_ROOT contains the ARM64 system emulator. SENEMOS_VM_DISK is
  the read-only Fedora test disk. Set SENEMOS_VM_FEDORA_DTB,
  SENEMOS_VM_FEDORA_INITRD, SENEMOS_VM_CHARGE_DTB and SENEMOS_VM_CHARGE_INITRD
  to the matching test fixtures. Pin SENEMOS_VM_DIGEST to the SHA-256 of the
  five lowercase digest lines in order (emulator, Fedora DTB and initrd,
  charge DTB and initrd), one newline after each. Both guests run without
  networking using snapshots.

The launcher measures `${XDG_CACHE_HOME:-$HOME/.cache}/uke-build` before
and after a build. Keep the offline inputs and host SDK in this shared
cache. Preparation reserves up to 2560 MiB for a missing ARM64 root and
16 MiB for the test guest within the 8 GiB cache budget. Existing files
are preserved when the budget would be exceeded.

The full run requires 44 GiB free (20 GiB for temporary data and a
24 GiB operating reserve), 500000 free
inodes and 8 GiB of available memory. JOBS accepts 1 through 32. The worker
runs the full rpmbuild recipe including dependency and package tests. Native
LLVM targets AArch64. Standalone GCC test fixtures and host sanitizer tests run on x86-64
to support LeakSanitizer's thread inspection. The QTEE information test
requires ARM64 even when sanitized. The camera, panel and root selection
checks also inspect the compiled ELF headers. Their sanitized executables
run under ARM64 Linux with the original timeouts in a diskless system
guest with leak detection enabled, no network and no physical firmware access.
The private ARM64 executable handler also runs direct `--legacy` and
`--entries` invocations of those fixtures. Preflight compares their output
byte for byte, including binary data.
A separate Rust check rejects
foreign ELF files and Python in the shipping tree and boot archives.

The unprivileged dracut test uses `--no-kernel`. Fedora may report the
missing module directory and a restricted ldconfig chroot. The probe still
requires a successful dracut exit, the ARM64 shell and tools, and a clean
archive audit. Full builds also require both guest boots.

## Output and trust

A successful run replaces `.senemos-arm64/production` atomically. See
`--status` for the path. The directory includes the main, core, singleboot,
devel and deploy-control RPMs, public key, fingerprint, source digest,
kernel release, boot test log, deployment inventory and SHA256SUMS.
The offline companion verifies the exact locally built files.
The status display compares the default source SHA-256 with the digest
recorded for the last full output. Those values can differ for candidates
that share a release name. A locked production job also shows its mode
and the requested source digest while its temporary directory is active.
The digest identifies the request before verification finishes. An
unlocked record from an interrupted run is ignored.
Use `--verify-production SRPM SHA256` for full integrity and boot checks.
For a kernel with the OSS runtime layer, the builder checks all 14 hardware
groups in the extracted package. This covers configuration, built-in
functions, module paths and defined ELF functions. The group checks include
the eight extra modules in 7.3.8-35 beyond the 819 checked by deploy-control.
Together they cover all 827 modules of that release. Use
`bash tools/build/test-pc-oss-groups.sh /path/to/extracted/module/tree`
for the missing-feature tests. Device behavior requires physical testing.

Verification repeats signature, inventory, kernel module, boot archive,
Fedora login and early charge checks. Keep the private signing directory
`.senemos-arm64/production-keys` local and mode 0700. It contains a dedicated
unattended key. The public key shipped with an output cannot establish trust
on its own.

These local builds are for PC qualification. Keep them separate from COPR
packages even when the release matches. The launcher does not publish, import
keys into system trust, install on a device, stage a slot or reboot. Retain
the verified rescue and use the separately authorized signed DNF and A/B
workflow for device qualification.

## Combined local candidate test

Run the following command after a full build. Supply the source RPM and
the two independent SHA-256 digests from the reviewed source and signed
core build records. Use an offline RPM database snapshot and the extended
driver test tree described below.

```sh
./senemos-derle.sh --test-candidate TREE RPMDB SRPM SHA256 CORE_SHA256
```

The command holds the build lock across package verification, both boot
tests, deliberate module and configuration failures, both DNF transaction
plans, the extended driver tests, the disposable ARM64 guest and the SDK
checks. It verifies the current signed output and requires the active
kernel-devel header manifest. Older packages can be checked separately
with `--verify-production`. Keep the trusted source RPM, its input tree
and the database snapshot unchanged during the run. No packages are
installed. Physical tests and signed distribution delivery remain separate.

## Offline DNF test

After verifying the output, run
`./senemos-derle.sh --test-transaction /path/to/offline/rpmdb.sqlite`.
Use an inactive ARM64 Fedora 46 snapshot with the runtime dependencies
and an earlier kernel. A second test uses the prepared build root database
for devel dependencies. Both use copies in a network namespace with
repositories disabled, no scriptlets, no triggers, test mode, local
signature checks and no pruning of installed kernels. The test runs
with and without the required matching deploy-control package. It rejects
unexpected removals, downgrades and replacements and checks for an unchanged
installed package list. A real device has its own package set, trust and retention
policy. This test performs no system installation, slot change or reboot.

## Local ARM64 driver tests

Use `./senemos-derle.sh --test-oss-arm64 TREE ASSETS` on the development PC.
Supply the prepared Linux tree at the entry to the OSS runtime layer and
the trusted, unpacked `uke-oss-runtime-738` directory from the same build.
A reduced tree containing the required inputs also works. Include the
generated touch fixture, native-profile tests, DRM helpers and EVA header.
For layers containing ufs-lu.c, include drivers/ufs/core/ufshcd.c after
the cumulative MCQ and stable patches.
For the VFE cleanup, supply `drivers/media/platform/qcom/camss/camss-vfe.c`
after the IFE860 crop-position layer.
The checks reject stale inputs and work on temporary copies.

Use `./senemos-derle.sh --test-oss-arm64 TREE SRPM SHA256` to run the
same tests directly from a trusted source RPM. Supply the full independent
SHA-256 digest of the package. The runner checks the source package identity
and the runtime archive digest, then extracts only the flat OSS layer.
The tree must still match the inputs before that layer is applied.
Both forms run code from the specified source. Use reviewed sources only.

Append `--extended` to the source RPM command to test all four OSS driver
layers (Sources652 through 655) together. In addition to the runtime inputs,
provide the files from each earlier layer's `before.sha256` manifest at
its patch entry point, plus `sound/soc/qcom/qdsp6/audioreach.h` and
`include/uapi/sound/compress_params.h`. These inputs may share a reduced
tree because the four patch sets modify disjoint files. The runner reads
the RPM payload once, verifies each selected archive and checks the patched
files before and after the tests. Additional coverage includes ath11k
network detection and TWT, FastRPC registration and concurrent capability
queries, and compressed AudioReach descriptors. The controller configuration
in Source653 is checked for integrity here. The RPM checks cover the actual
controller modules.

This mode uses the existing local ARM64 root, Clang, GCC, Rust and the
pinned user-mode QEMU binary from the private build settings. It runs the
native tests with their sanitizer and Rust warning checks, and repeats the
C fixtures and Rust camera tests on ARM64 with static linking. The host
Rust compiler and the ARM64 Rust standard library must match. The tests
use simulated devices.
They do not produce packages, modify the build output or access the tablet.

## External module header verification

The local RPM verifier checks the development archive against the pinned
source RPM. For the active header recipe, it compares eight regular files in
the extracted development RPM with the expected paths and SHA-256 digests.
The old development archive used for the signed .35 replay and the initial
.36 builds is identified by its digest and reported as a legacy recipe.
This does not certify its headers against the active build layers.

## Encrypted data partitions in a disposable ARM64 guest

Use `./senemos-derle.sh --test-storage-arm64 CORE_SHA256` on the PC with
the trusted SHA-256 of the signed local core RPM in the production output.
This argument identifies the binary RPM. The command requires a tmpfs
at /tmp with 2 GiB free, at least 4 GiB available RAM, the existing Fedora
ARM64 toolchain and VM inputs, cryptsetup, e2fsprogs and sfdisk with
4096-byte sector support.

The runner checks the local signing fingerprint and the unified proof
kernel, then boots that kernel with a small synthetic root on a private
226 MiB virtual disk. The two data partitions exercise ext4 fscrypt v2
and LUKS2 with dm-crypt and ext4. Credentials are generated per run.
The test covers key removal while a file is open, remounting, refusal
of an unrelated key, reading after unlocking, reopening with a recovery
slot, a backup header and searches for four known strings. The VM has no
network or host block device. The guest executable and keys exist only in
temporary test files. Keep them out of RPMs and boot images.

This mode exercises software fallback. Encrypted root boot, hardware-wrapped
keys, secure firmware, physical UFS and recovery on the tablet require
separate validation.

## Driver group in the ARM64 guest

`./senemos-derle.sh --test-drivers-arm64 CORE_SHA256` runs the storage
checks plus the following tests in a single VM. It also requires the
existing ARM64 ALSA development files and QEMU USB audio, keyboard and
xHCI support.

- Allocate and synchronize system DMA buffers, close duplicated file
  descriptors and check the second mapping after releasing the first.
- Compress and read back 64 pages with each of seven zram algorithms.
  Reset only the guest's own empty test device between runs.
- Load xt_connbytes and check registration for IPv4 and IPv6.
- Verify a USB keyboard and load the xpad, Microsoft, Sony, PlayStation and
  Nintendo modules. A virtual Bluetooth gamepad exercises the Microsoft
  driver, evdev, joydev and both nonzero and stop rumble reports.
- Send 15,360 stereo PCM frames at 48 kHz to the virtual USB audio sink
  and drain the stream. No physical sound output is attached.
- Use UHID with a synthetic Bluetooth report to exercise all 8,192 Focus Pen
  pressure values, duplicate samples, invalid levels, close and reopen, and
  removal with an active reader.

These tests exercise the signed kernel on virtual hardware. Physical
controller behavior, DSP routing, audio quality, GPU performance, real
Bluetooth transport and pen coordinates remain outside the guest.
