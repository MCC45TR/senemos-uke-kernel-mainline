# Android 17 framework build for the POCO Pad X1

This build targets the ARM64 system, system_ext and product partitions
of `lineage_uke_senemos-cp2a-userdebug`. It includes the LineageOS
Wi-Fi tablet configuration and Uke overlays. The product declares
POCO Pad X1 and leaves build identity to the Android build system.
The upstream device makefiles reference a separate kernel repository.
Its prebuilt and headers are inputs to the upstream build graph only.
Keep Senemos kernel development on the development PC.

## Source preparation

Run on a fresh, unprivileged x86_64 Linux build host. Follow the
[AOSP host requirements](https://source.android.com/docs/setup/start/requirements)
and install Git LFS, xmllint, the Android build dependencies and the
[Android repo launcher](https://gerrit.googlesource.com/git-repo/+/refs/tags/v2.75/repo).
Use the v2.75 launcher with SHA-256
`d5a78beb87231cadcab6cf40a4db7ea563db70e67a21c249c99090fed6b448a7`.
The upstream repo tool requires Python on the build host to process
nested manifests and export resolved revisions. Keep all host tools
out of the tablet and kernel payloads.

Use a separate, empty source directory on a case-sensitive filesystem.
Run these commands from this directory in the Senemos checkout.

```bash
mkdir "$HOME/android-uke"
./host.sh init "$HOME/android-uke"
./host.sh probe "$HOME/android-uke"
./host.sh check "$HOME/android-uke"
```

The first three commands resolve the
[LineageOS manifest](https://github.com/LineageOS/android/tree/8f999e214b9134cad51f34ff78ac62cb9c1db8a1),
add the [Uke projects](https://github.com/Xiaomi-Pad-7-Pro-Resources/local_manifests/blob/39dd7cabc4b53cbf5dfb1a16821f82e8735c9245/manifest.xml),
fetch the device and common configuration trees and stage the product.
The local manifest pins seven device dependencies, build/make and
vendor/lineage. Other branch references resolve during the full sync.
Keep the resulting `.repo/uke-sources.xml` and the Senemos Git revision
with the private build results. Use a fresh checkout for a new baseline.

## Framework build

Allow at least 450 GB free before source sync and 200 GB free before
compilation. Keep signing keys, tablet data and calibration files off
the build host. Check vendor source access and redistribution rights
before syncing or sharing artifacts.

```bash
./host.sh sync "$HOME/android-uke"
./host.sh build "$HOME/android-uke"
```

The output directory is `out/uke-framework/target/product/uke`.
Inspect `framework.sha256` and the three images locally. This target
does not build a deployment archive, a boot image or a Senemos kernel.
Do not flash these intermediate images. Hardware integration requires
the matching Senemos vendor, ODM and module sets, a signed AVB chain,
accurate unlocked boot state, working encrypted data and a recovery
path. See the [boot selector guide](../../../docs/architecture/boot-selector.md).
