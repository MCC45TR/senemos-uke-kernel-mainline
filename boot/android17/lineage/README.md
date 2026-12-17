# Android 17 framework build for the POCO Pad X1

This build targets the ARM64 system, system_ext and product partitions
of `lineage_uke_senemos-cp2a-userdebug`. It includes the LineageOS
Wi-Fi tablet configuration and Uke overlays. The product declares
POCO Pad X1 and leaves build identity to the Android build system.
The build also requests the DRM Composer APEX, minigbm allocator,
Mapper5 and the ARM64 Mesa drivers. The upstream device makefiles
reference a separate repository for kernel headers and module lists.
The Senemos product excludes the prebuilt kernel, DTBO and module
lists from the framework output. Keep kernel development on the PC.

## Source preparation

Run on a fresh, unprivileged x86_64 Linux build host. Follow the
[AOSP host requirements](https://source.android.com/docs/setup/start/requirements)
and install Git LFS, xmllint, jq, the Android build dependencies and the
[Android repo launcher](https://gerrit.googlesource.com/git-repo/+/refs/tags/v2.75/repo).
Use the v2.75 launcher with SHA-256
`d5a78beb87231cadcab6cf40a4db7ea563db70e67a21c249c99090fed6b448a7`.
The upstream repo tool requires Python on the build host to process
nested manifests and export resolved revisions. Keep all host tools
out of the tablet and kernel payloads.

Use a separate, empty source directory on a case-sensitive filesystem.
Run these commands from this directory in the Senemos checkout.
Keep the adjacent `../msm` directory and the storage scripts under
`../../initramfs/android` with it.

```bash
mkdir "$HOME/android-uke"
./host.sh init "$HOME/android-uke"
./host.sh probe "$HOME/android-uke"
./host.sh check "$HOME/android-uke"
```

These commands resolve the
[LineageOS manifest](https://github.com/LineageOS/android/tree/8f999e214b9134cad51f34ff78ac62cb9c1db8a1),
add the [Uke projects](https://github.com/Xiaomi-Pad-7-Pro-Resources/local_manifests/blob/39dd7cabc4b53cbf5dfb1a16821f82e8735c9245/manifest.xml),
fetch the device and common configuration trees and stage the product.
The local manifest pins seven device dependencies, build/make and
vendor/lineage. Other branch references resolve during the full sync.
Keep the resulting `.repo/uke-sources.xml` and the Senemos Git revision
with the private build results. Use a fresh checkout for a new baseline.

The staging step generates product files under `device/uke/senemos`
and a target-specific `vendor/extra/BoardConfigExtra.mk`. It preserves
the upstream device checkouts and refuses conflicting files. It
excludes the reference device's OTA URL and replaces the Bluetooth
and USB names. Keep the original approved update and recovery path.

## Graphics inputs

Before full sync, prepare the five ARM64 libraries and their notices
using the [Mesa input guide](../../../docs/architecture/boot-selector.md).
On the development PC use a new output directory on each revision.

```bash
mkdir -p "$HOME/android-uke/vendor/uke"
../msm/prepare-mesa.sh "$LINARO_TGZ" "$TURNIP_SHARE" "$HOME/android-uke/vendor/uke/mesa"
```

For a separate build host, stage only this verified directory under
the same relative path in its Android checkout. Keep proprietary
files and build outputs private. The host checks the Blueprint file,
library and notice hashes, file count and file types before syncing.
Use `tests/boot-dispatch/android17-lineage.sh ANDROID_ROOT XIAOMI_VENDOR_ROOT`
from the Senemos repository for the PC Make check. Pass the two
directories `uke` and `sm8635-common` under the second argument,
each containing its original vendor makefiles.

## Private storage inputs

Both sync and build check the common vendor makefile and its 96
copied init and shell inputs. The product uses the same reviewed
fstab for first stage, vendor and the board configuration. It omits
automatic formatting, keeps persist read-only without journal replay
and retains the firmware-only charger table. Ten vendor and ODM init
files omit operations on calibration, rescue, logfs and numbered UFS
partitions. Generated files stay in `device/uke/senemos-storage`.
The build checks the resolved copy destinations before compilation.

Run `tests/boot-dispatch/android17-lineage-storage.sh ANDROID_ROOT XIAOMI_VENDOR_ROOT`
on Linux with e2fsprogs and the original private vendor sources.
Supply the private Uke firmware directory as a third argument to include
PenguinOS vendor image tests. The test uses disposable ext4 files. The [storage profile](storage.json)
pins sources only. Final vendor and ODM images require a separate
review with their image hashes and the matching signed boot chain.
The boot selector requires a separate Linux root, Android userdata
and F2FS metadata. Never use a Fedora root labeled `userdata` as
Android data.

## Framework build

Allow at least 450 GB free before source sync and 200 GB free before
compilation. Keep signing keys, tablet data and calibration files off
the build host. Check vendor source access and redistribution rights
before syncing or sharing artifacts.

```bash
./host.sh sync "$HOME/android-uke"
./host.sh build "$HOME/android-uke"
```

Sync uses two parallel jobs and retries transient fetch failures. After
an interrupted sync, rerun the sync command in the same checkout. It
reuses downloaded objects and skips fetching pinned commits already
available locally. After a successful sync, resume an interrupted build
with the build command. Keep the resolved manifest and output directory
together. The build checks the manifest again before invoking Soong.

On a rate-limited host, wait for the service to recover and use
`UKE_RESUME_SYNC=1 ./host.sh sync "$HOME/android-uke"` with the same
manifest and unmodified checkout. This mode requests unfinished
projects one at a time. It uses the checkout timestamps from repo
v2.75 to select downloads, then runs a local sync across the complete
manifest and the same source checks. Use the regular sync command to
refresh every branch or repair missing Git objects.

The output directory is `out/uke-framework/target/product/uke`.
The build checks the resolved Soong product before compilation.
Inspect `framework.sha256` and `graphics.sha256` locally. The latter
lists the APEX and eight ARM64 executables or libraries. It does
not cover a complete vendor partition or its dependency closure.
This target
does not build a deployment archive, a boot image or a Senemos kernel.
Do not flash these intermediate images. Hardware integration requires
the matching Senemos vendor, ODM and module sets, a signed AVB chain,
accurate unlocked boot state, working encrypted data and a recovery
path. See the [boot selector guide](../../../docs/architecture/boot-selector.md).
