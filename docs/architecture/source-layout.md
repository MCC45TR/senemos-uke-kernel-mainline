# Source layout

`kernel/overlay/` mirrors Linux paths for the Uke ARM64 entry code, Qualcomm
device-tree inputs, CAMCC and CAMSS, DRM, SSC IIO, the NT36532 touchscreen,
USB Type-C, UFS and ASoC. Devicetree schemas and sysfs interface
specifications live beside the kernel inputs under `Documentation/`.

`kernel/configs/base/` contains shared ARM64 and Fedora fragments. The Uke
board fragment lives in `boards/`, optional fragments in `features/` and
the native configuration in `profiles/`. The active configuration is
computed by the RPM spec.

`kernel/patches/series` records the initial adaptation order.
`release-delta.series` records the last three patches appended to the signed
7.3.5-45 parent. The RPM spec retains the order and checks for the intervening
cumulative layers.

`kernel/source-layout.tsv` maps each browsable release input to its digest and
exact source archive member. These files show the published inputs at their
source preparation stages. Later patches in the spec can modify those
inputs. The published SRPM preserves the complete build graph and archive
identities. The worker rejects a browsable file that diverges from its
corresponding input.

`boot/` exposes files from the signed boot recipe. Build these through the
RPM worker, which supplies the other boot assets and the prepared kernel.
`tests/fixtures/` contains archived fixture sources. The RPM spec runs their
corresponding checks with the matched driver source and toolchain.

The unified initramfs composer and dispatcher under `boot/initramfs/` are
repository-owned inputs. The archive mapping in `kernel/source-layout.tsv`
continues to describe the inherited boot recipe. The fixture contract in
`tests/boot-dispatch/` builds two gzip/newc payloads and validates a shared
initramfs before the VM test exercises both PID 1 handoffs.

The dispatcher accepts Volume Up from the fitted `gpio-keys` evdev device.
A held key selects Android immediately. With that device present and the
key released, it accepts a new press for two seconds after displaying a
console prompt. A timeout uses the default Fedora path. Set
`UKE_QEMU_VOLUME_KEY_TEST=1` when running the VM contract with `socat` and
`jq` to test Volume Up and Volume Down after the prompt.

Prepare the Fedora operand with
`boot/initramfs/dracut/unified/build-fedora-payload.sh` from the final staged
Fedora ramdisk tree. The layer checks the original storage units and adds
root admission before fsck. The dispatcher writes the dedicated Linux
root arguments before dracut starts.

For an enrolled AxionOS recovery payload, pass `--axion-rescue` after
the kernel module arguments. The build verifies the early UFS and verity
modules against the same kernel inventory, certificate and release. It
adds their original signed bytes under `/usr/lib/uke-axion-rescue/modules`
for the recovery PID 1 entry's direct module loads.
Pass the recovery input directory, its inventory SHA-256 and the kernel
source commit after that option to include the recovery entry. The directory
contains `axion-rescue-init`, Fedora's `switch_root`, `policy`,
`key.pub`, `manifest.bytes`, `manifest.sig` and `SHA256SUMS`.
Generate the inventory with `sha256sum` in that order. Use an enrollment
verified against the logical partition readback before preparing the inputs.
The payload builder checks the inventory hash supplied by the caller, the
signature and kernel context, and the staged file contents.

The explicitly selected unified profile uses
`kernel/patches/boot/uke-unified-bootargs-737/build-with-layer.sh` around
`boot/image/link-unified-image.sh`. Run the latter after the cumulative
module build and before the signing key is discarded. It changes the two
boot inputs for command line and embedded initramfs and gives binderfs the
three device names AxionOS init expects. It then links the common Image
with the original module certificate. The unified ABL allowlist
preserves an Android boot partition UUID and AVB size, hash algorithm and
digest when the firmware supplies them as boot arguments. External
bootconfig remains available to Android. `boot/image/package-unified.sh`
packages that image in one v4 container and verifies the embedded inputs
and package manifest by reading the container back.

`packaging/rpm/kernel/archive-unified-proof.sh` creates the proof source
archive from a pinned repository commit. The proof spec renderer takes the
cumulative unstable recipe, that archive and the assigned release number.
It enables dm-verity FEC before building the common module set and links
the shared Image alongside the inherited runtime outputs. The Image embeds
the dedicated Fedora ramdisk and an Android bootstrap. The default recipe
uses the PID 1 fixture. Supply `uke-unified-axion-inputs.tar.xz` as the
optional final renderer argument to use the pinned AxionOS bootstrap. The
input archive carries `init_boot.img` and `fstab.qcom` from the release
identified in `boot/initramfs/android/axion-uke-20261123.json`.
The build wrapper also applies Christian Brauner's Linux VFS patch series
from `kernel/patches/fs/` before the inherited and shared Image builds.
The series preserves the filesystem state Android's property service
threads still use after PID 1 separates its mount namespace, and includes
the companion correction for `pivot_root()`.
[Upstream VFS patch series](https://lkml.iu.edu/hypermail/linux/kernel/2611.2/13079.html)

The cumulative producer verifies the linked image and reports the boot, kernel,
initramfs and module digests in its build log. Earlier signed proof RPMs stored
the experimental image and its receipts under `/usr/share/senemos/uke-unified-proof/`.
For a cumulative unstable recipe with those build checks already present,
`packaging/rpm/kernel/render-unified-core-spec.sh` refreshes the source pin and
includes the shared image and its receipts in the existing core RPM under
`/usr/share/senemos/uke/<kernel-release>/unified/`. The existing updater reads
its default image from `/usr/lib/senemos/default-boot.img`. Verify and extract
the shared image with `boot/image/verify-unified-boot-rpms.sh`, passing the
signed core RPM, the RPM trust database, the pinned source commit and a new
output directory.

On the AxionOS path, the selector admits a unique fitted persist partition
alongside the Fedora and Android storage roles. It marks persist read-only
at the block layer before the Android init handoff and verifies the resulting
state. The paired vendor fstab also mounts persist read-only with journal
replay disabled. AVB preparation checks that fstab directly in the vendor image.

For a proof that includes the enrolled Fedora recovery inputs, export
`UKE_UNIFIED_FEDORA_RESCUE_INPUT_DIR` and
`UKE_UNIFIED_FEDORA_RESCUE_INPUT_SHA256` together. The enrollment binds
the proof source commit, and the proof manifest records the recovery input
inventory SHA-256. These inputs provide the recovery environment for a
separately qualified boot selection.

`boot/image/prepare-axion-unified-vbmeta.sh` makes offline verification
metadata for the AxionOS proof with a supplied signing key. It checks the
proof's Image and module inventory, pins the auxiliary images to the
ROM release, and records the shared boot hash. To bind modified logical
images in the same root vbmeta, pass the directory containing `vendor.img`
and `odm.img` followed by the host `veritysetup` executable. The tool
checks their original AxionOS capacity and hashtree geometry, verifies
the SHA-256 trees and regenerates the two-root FEC data for comparison.
The other AxionOS descriptors are retained, including the unchanged
`vbmeta_system` chain. The resulting metadata, image hashes and public
key stay with the proof.

Pass `--recovery-leaf LEAF_DIR RECEIPT_SHA256` before the other arguments
to include an independently prepared AxionOS recovery image. The tool
checks the leaf's image and source receipt, then verifies the signed root's
direct recovery descriptor. The bundle includes the full recovery image.
Fitted bootloader acceptance is verified separately.

`boot/image/verify-unified-boot-rpms.sh` extracts the shared boot proof
from the signed AxionOS proof and core RPMs. Pass the two RPMs, the
isolated COPR trust database, the expected proof source commit and a new
output directory. The verifier reads back the packaged boot, kernel and
embedded archives, compares the module inventory and certificate, and
checks the required early Android modules against the core package.

The host preparation tools in `boot/initramfs/android/` validate a static
Android first-stage ramdisk and stage signed modules for the matching
kernel release and certificate. `assemble-first-stage.sh` preserves the
generic archive records and adds the digest-bound product fstab and module
tree. Its receipt binds those inputs to the resulting archive. The ROM
product supplies the partition layout and compatibility policy.

For an offline AArch64 archive check on another architecture, pass the
native host inspector as the optional final argument to
`boot/initramfs/build-unified-initramfs.sh`. The embedded dispatcher remains
the AArch64 executable supplied to the composer.

## Working with the 7.3.x branch

The branch contains the pinned release inputs and later development layers,
including Linux 7.3.8. Choose the exact kernel and RPM revision from the
matching recipe. A branch tip alone does not identify a signed build.

Keep new Linux files at their upstream paths under `kernel/overlay/`.
Group patch sets by subsystem under `kernel/patches/`, for example
`drm/msm/`, `media/iris/`, `net/wireless/ath11k/` and `soc/qcom/`.
The `platform/` directory holds ordered changes spanning several subsystems.
Keep the directory name used as the RPM archive root and the filenames in
each series intact. The packaging helpers select the parent directory
before creating an archive.

Place tests under the matching subsystem in `tests/`. Use `make validate`
to build the host tools, check release inputs and exercise the Android
source review and image configuration fixtures. Device tests require a
separate target.

The signed boot recipe maps to `boot/initramfs/make-initramfs-base.sh`.
For a prepared boot recipe with the optional emergency terminal sources,
stage `boot/initramfs/make-initramfs-emergency.sh` alongside the recipe's
C++ sources and dracut modules. Its touch path requires reviewed firmware
inputs in `UKE_INITRD_TOUCH_INPUTS`.
