# ARM64 development builds on an x86-64 PC

Run `./senemos-derle.sh` with no arguments for a local build. The launcher
uses the prepared `linux-7.3.9-uke` tree and `local-seed.config`. It builds
the Image, modules and Uke DTB in one Kbuild invocation and writes two
signed development RPMs to `senemos-son/rpms/`. The log reports preparation,
compilation, module installation and packaging times separately.

The launcher looks for both inputs together under `pc-development/` in
the private workspace. Without that directory it uses the original pair
in the workspace root. An incomplete pair fails before building. The
selected paths appear in `--status`. The production guest keeps its
original source. Use `SENEMOS_SOURCE` and `SENEMOS_CONFIG` to override
the development inputs. The prepared tree must already contain the changes
to test. This path does
not apply source RPM patches or run the production checks and VM tests.
`--development` is an explicit synonym for the default.

```sh
./senemos-derle.sh
./senemos-derle.sh --rpm-only
SENEMOS_SOURCE=/path/to/linux SENEMOS_CONFIG=/path/to/config ./senemos-derle.sh
```

Select `--production` for the [offline full build](pc-production.md) with
the reviewed source RPM, five packages, boot payloads and boot tests.

Run the helper as a regular user on Linux with a prepared Uke Linux
7.3.9 source tree. Edit the prepared tree directly or pass the path to an
updated tree. Supply a matching ARM64 configuration and an existing
private parent directory on the same disk as the desired results.

```sh
JOBS=32 tools/build/pc-arm64.sh /path/to/linux /path/to/config /path/to/state
```

Use native x86-64 LLVM tools with the AArch64 target, Rust with library
sources, bindgen, libclang, and the normal host Kbuild dependencies.
Set `PATH`, `LIBCLANG_PATH` and `RUST_LIB_SRC` for the host toolchain
before starting. The default parallelism is the available CPU count
capped at 32. The same job count controls module compression and RPM
packaging, including `--rpm-only`. The helper uses
`7.3.9-uke-local` ABI. It clears the initramfs path from the copied
configuration. It does not assemble boot images, submit RPMs or access
the tablet.

The default command also creates two signed AArch64 RPMs in
`latest/rpms/`, alongside a local public key and a separate SHA256SUMS.
The core package requires the matching modules release. Both install under
`/usr/lib/senemos/development/7.3.9-uke-local/`. They contain development
artifacts only. They cannot stage a bootable tablet update. Keep the
signed release packages and A/B workflow for device delivery.

Append `--rpm-only` to package the last successful build without invoking
Kbuild. This mode checks the original manifest and replaces only the RPM
directory. Append `--image-only` to skip RPM production on a new build.
Use Fedora RPM tools including rpmbuild, rpmsign, GnuPG, cpio, zstd and
GNU coreutils with atomic directory exchange support. Packaging requires
1 GiB of free space beyond the 24 GiB reserve.

The first packaging run creates a dedicated unattended development key
under the private `.senemos-arm64/rpm-keys/` directory. Keep this directory
private and outside backups shared with others. Only the public key
appears in the result. Verification uses a temporary RPM database and
leaves system trust unchanged.

Use `--status` to see the last successful local RPM revision and the next
number. Both packages use the same numeric release, for example
`7.3.9-45.fc46` followed by `7.3.9-46.fc46`. Every successful RPM publication,
including `--rpm-only`, consumes one number. Failed attempts and
`--image-only` leave the counter unchanged. The kernel ABI stays
`7.3.9-uke-local`. The local sequence never reserves a COPR release.

The build lock protects `.senemos-arm64/last-rpm-7.3.9`. A fresh state
starts at 1 unless seeded from a known successful revision. The counter
survives output cleanup. The published `rpms/REVISION` allows recovery
if publication completed just before an interruption.

Each parent has a single locked `.senemos-arm64` directory. Reserve
32 GiB free before starting. The main compile stops if free space
drops to 24 GiB. Interrupted scratch is discarded on the next run.
Keep edits and other data outside this directory. A successful build
replaces `latest` with the Image, Uke DTB, stripped modules archive,
configuration, symbol maps, public signing certificate and SHA256SUMS.
A compile failure leaves the previous result available. The generated
private module key is discarded with the scratch files. The local RPM
signing key persists across builds.

Run `tools/build/test-pc-arm64.sh /path/to/state` to exercise locking,
failed builds and replacement with a small synthetic tree. Pass a second
argument pointing to a real `latest` directory to test the default packaging
path, rejection of corrupted inputs and reuse of the signing key.

## Incremental builds

The workspace launcher can select an editable tree and seed through
`SENEMOS_SOURCE` and `SENEMOS_CONFIG`. Set `SENEMOS_INCREMENTAL=1` for a
persistent source location. The worker reuses one object directory from
the shared cache when the configuration, compiler identity, script and
source location match. Kbuild checks the individual file dependencies.
The private module signing key is removed before caching. Failed builds
discard scratch objects. Use `SENEMOS_INCREMENTAL=0` for isolated builds.
