# PenguinOS on the shared Senemos kernel

This development profile targets the POCO Pad X1 (Xiaomi Uke).
It separates the ARM64 Linux build on the development PC from the
PenguinOS Android 17 build on an x86_64 host. Use the same Senemos
source, device tree, configuration and module signing identity for
Fedora and Android. Keep the original Fedora boot and recovery paths.

## Local kernel

Use the prepared Senemos Linux 7.3.9 source and its matching ARM64
configuration. Apply the existing `kernel/configs/features/uke-android17.config`
fragment to a dedicated configuration copy. It enables the legacy
cpuset mount and the wakeup sources used by the UFS RPMB listener.
Keep the 100-name limit and collection of inactive wakeup sources.
Use the normal PC
`./senemos-derle.sh --image-only` workflow in a separate development
output. Retain forced initramfs support. Do not transfer kernel signing
keys to a build host.

Run these commands from the Senemos repository on the PC with the
Fedora dtc tools available. The optional last directory must be new.

```bash
tests/boot-dispatch/android17-penguin.sh "$LINUX_SOURCE" "$SENEMOS_OUTPUT"
tests/boot-dispatch/android17-penguin-vold.sh "$ANDROID_ROOT" "$LINUX_SOURCE"
tests/boot-dispatch/android17-penguin-vm.sh "$SENEMOS_OUTPUT"
boot/android17/penguin/check-senemos.sh "$LINUX_SOURCE" "$SENEMOS_OUTPUT" "$NEW_MODULE_TREE"
```

The VM test needs Clang, LLD, QEMU for ARM64, sfdisk and mkfs.ext4.
It boots the unmodified 7.3.9 development Image using a temporary
GPT disk and confirms Linux PID 1 and power down. Android init and
the tablet hardware require separate validation.

The kernel check covers both native and hosted profiles, the Image, DTB,
embedded configuration, module signatures, ABI and load order. It
requires the ABL handoff functions, UFS and USB overlays and panel
selection table in System.map. It checks for the SCM entry points,
QTEE platform binding and UFS BSG support needed by the listener.
It also checks for built-in SMCCC TRNG support so that early Android
services can use hardware randomness before vendor module loading.
The standalone DTB identifies the board.
Keep the bootloader-supplied hardware description for the kernel's
early transformation. Do not substitute the standalone DTB.
The shared profile contains 35 first-stage modules. Standalone Android
uses 38. Both profiles include three system modules for FUSE, uinput
and UHID, and 22 display and touch modules. Regenerate
older two-group trees. Preserve the release and SHA-256 receipt.
First-stage Android init reads `modules.options` to request wrapped keys
from Qualcomm ICE before the UFS host probes. Regenerate older trees
with empty options. Check the actual UFS key capabilities on the tablet
before using encrypted data. QEMU can verify module arguments and order only.
The offline vold test needs the synchronized Android Git objects, Clang,
llvm-objcopy and GCC. It compares synthetic ARM64 ioctl headers for both
wrapped key formats and exercises the Senemos compatibility code.

A development Image with no embedded archive cannot boot this product
by itself. The signed production composition still needs the shared
initramfs, verified Android handoff and matching module inventory.

## Dedicated Android kernel for boot header v4

Use a separate build workspace with the normal senemos-derle.sh
launcher. Use the resolved config of the shared Senemos Android
development build as the baseline. The source helper makes an isolated
copy, scopes the Fedora root selector to the shared profile and enables
the bootloader command line and external ramdisk on the Android target.
Allow at least 32 GiB free in addition to space for the source copy.

```bash
pg="$SENEMOS/boot/android17/penguin"
"$pg/prepare-standalone.sh" "$LINUX_SOURCE" "$SENEMOS_OUTPUT/config" "$PREPARED"
SENEMOS_SOURCE="$PREPARED/linux" SENEMOS_CONFIG="$PREPARED/android.config" \
    ./senemos-derle.sh --image-only
dev="$PWD/.senemos-arm64/latest"
"$pg/check-senemos.sh" --standalone "$PREPARED/linux" "$dev" "$MODULES"
"$pg/first-stage.sh" --payload-only "$GEN_INIT_CPIO" "$INSPECTOR" \
    "$dev" "$MODULES" "$PRODUCT_OUT" "$fstab" "$ARCHIVE_DIR"
```

The verifier compares the embedded config against the baseline and
checks the signed module groups. The standalone vendor ramdisk loads
the PMIC SDAM provider before the NVMEM reboot-mode consumer. It also
loads the PON parent for the power and reset keys. Rebuild older
standalone module trees and regenerate the vendor boot image and its
AVB descriptors together. QEMU checks module loading. Physical key
events and bootloader entry require separate tablet tests.

To test the direct Android entry on
the PC, use the host tools listed in the first-stage guest section,
including fdtget, and export GEN_INIT_CPIO. Use a fresh log directory
for each run. Add --slot-b immediately after --standalone to test B.

```bash
"$SENEMOS/tests/boot-dispatch/android17-penguin-init.sh" --standalone \
    --framework "$PRODUCT_OUT" "$dev" "$MODULES" "$PRODUCT_OUT/ramdisk/init" \
    "$fstab" "$INSPECTOR" "$ARCHIVE_DIR" "$NEW_LOGS"
```

QEMU supplies the combined archive directly to the kernel. The
disposable disk uses the three real framework images, two module
filesystems and vendor and ODM fixtures. The guest uses temporary AVB
keys. The test excludes ABL, physical UFS and fastboot installation.
Keep these development outputs off the tablet.

### Standalone header v4

Use a private Uke vendor boot reference with the reviewed DT bundle and
board configuration. Supply the measured geometry JSON with product
`uke` and byte capacities in `partitions` for both slots. The composer
checks room for AVB metadata and reads back the three unsigned images.
It takes no command line, ramdisk or kernel from the reference.

```bash
"$pg/standalone-v4.sh" "$GEN_INIT_CPIO" "$INSPECTOR" "$dev" "$MODULES" \
    "$PRODUCT_OUT" "$fstab" "$UKE_VENDOR_BOOT" "$GEOMETRY" "$V4_DIR"
"$SENEMOS/tests/boot-dispatch/android17-penguin-init.sh" --standalone --full \
    --framework "$PRODUCT_OUT" "$dev" "$MODULES" "$PRODUCT_OUT/ramdisk/init" \
    "$fstab" "$INSPECTOR" "$V4_DIR" "$NEW_LOGS"
```

The full test requires the vendor build output and rechecks the QTEE
and storage inventory. It uses both actual vendor images in the guest.
Omit `--full` for the framework test with fixtures. Both modes compare
the unpacked kernel and ramdisks with the local inputs and feed the
platform archive followed by generic init to the guest. The guest
supplies its own boot configuration. Neither mode authorizes a flash.
The Android fstab expects dedicated encrypted data. A Fedora root on
userdata is incompatible with that layout.

### Offline factory image

Use the original Uke DTBO table without partition padding. Record the
digest of the reviewed V4_DIR/SHA256SUMS separately. The leaf builder
emits unsigned descriptors for the four physical inputs. The super
builder generates the two module filesystems, checks parity and reads
back all seven logical partitions from the Android sparse image.

The v4 boot header leaves the OS fields at zero. The primary AVB image
must supply both the Android version and the boot security patch.
The Uke board configuration assigns its boot patch level to the vendor
image as well. Review both declarations before signing. The framework
patch date is independent. A build declaration alone cannot establish
patch coverage or the device's rollback floors.

```bash
tests/boot-dispatch/android17-penguin-version.sh \
    "$ANDROID_ROOT/device/uke/penguin/board-common.mk" "$PRODUCT_OUT/vendor.img" \
    "$V4_DIR" "$V4_PIN" "$DTBO" "$GEOMETRY"
```

```bash
"$pg/standalone-leaves.sh" "$V4_DIR" "$V4_PIN" "$DTBO" "$GEOMETRY" "$LEAVES"
"$pg/standalone-super.sh" "$dev" "$MODULES" "$PRODUCT_OUT" "$GEOMETRY" b "$SUPER_DIR"
"$SENEMOS/tests/boot-dispatch/android17-penguin-init.sh" --standalone \
    --boot-chain "$DTBO" "$GEOMETRY" --full --super "$SUPER_DIR" --slot-b \
    --framework "$PRODUCT_OUT" "$dev" "$MODULES" "$PRODUCT_OUT/ramdisk/init" \
    "$fstab" "$INSPECTOR" "$V4_DIR" "$NEW_LOGS"
```

For A, use `a` in the builder and omit `--slot-b`. The guest compares
the logical partitions to independent inputs, uses the expanded super
image and verifies the boot descriptors with its ephemeral root. It
imports the six board settings and supplies virtual storage discovery.
For a virtual SoC bus, replace `--super "$SUPER_DIR"` with `--soc-guest`. This wraps
the virtio controller in a simple bus in the guest DT, supplies boot
device aliases and adds disposable misc, userdata and six ancillary
partitions. The test assigns the four Uke block types to their virtual
counterparts in a private copy of vendor, then regenerates its tree and
parity. No additional permissions are granted. Keep this separate from
the exact factory image test. The guest cannot validate board firmware
or hardware keys.
This is a whole-device factory layout with the opposite logical slot
empty. Never apply it to a running installation or use it in the
dual-boot RPM. Keep recovery intact. The development outputs have no
approved root signature, rollback floor or device installation plan.

### Check Fedora rollback copies before a shared boot trial

This PC check supports the 96 MiB header-v4 Fedora boot profile with
the root on userdata. Use a private 0700 directory with full 0600
partition copies. For each slot include `boot`, `init_boot`, `vendor_boot`,
`dtbo`, `recovery`, `vbmeta` and `vbmeta_system`, named like `boot_a.img`.
Supply a standard SHA-256 list for these fourteen basenames from
independent reads of the inactive devices and the running boot chain.
Verify that the active slot, update state and hashes stayed unchanged
throughout capture. Keep all copies private.

Use each slot's original `linux.img` file digest from its verified Fedora
kernel RPM, and the reviewed Uke DTBO payload and digest. Allow 2 GiB of
temporary space. The script compares the deployed command line separately
and checks the remaining boot image bytes against the RPM. The saved
copies retain their exact arguments and padding.

```bash
tests/boot-dispatch/android17-penguin-fedora-backup.sh \
    "$PRIVATE_COPIES" "$MEASURED_SUMS" "$RPM_A_SHA256" "$RPM_B_SHA256" \
    "$DTBO" "$DTBO_SHA256"
```

This verifies file identity, header and prefix consistency. It does
not authenticate the installed AVB chain, choose rollback indexes,
write a device or test physical recovery. Keep separate backups of
super, GPT and user files before considering any layout change.

### Check the offline Fedora backup profile

Use a verified capture-only initramfs, the ARM64 Fedora transfer program,
ARM64 e2image and fuser, and the signed ARM64 uke-control RPM. Supply independent
SHA-256 pins and a dedicated RPM database containing the trusted signing
key. The private profile uses the manual USB serial commands from Control.
It leaves the original initramfs USB service unchanged.

Run the following on an unprivileged x86_64 Linux PC with a static ARM64
user emulator, Bubblewrap and at least 512 MiB available on /dev/shm.

```bash
SENEMOS_QEMU="$EMU" SENEMOS_QEMU_SHA256="$EMU_SHA" \
    bash tests/boot-dispatch/fedora-dualboot-profile.sh \
    "$CAPTURE" "$CAPTURE_SHA" "$SOURCE" "$SOURCE_SHA" "$E2IMAGE" "$E2IMAGE_SHA" \
    "$CONTROL_RPMDB" "$CONTROL_RPM" "$CONTROL_SHA" "$FUSER" "$FUSER_SHA"
```

This checks the private member, service definitions, board identity
command and USB command handling in isolation. It creates a temporary
pair and removes it on exit. It does not read a tablet or back up files.

To test automatic return after a failed connection, insert
`--boot "$QEMU_SYSTEM_AARCH64" "$QEMU_SHA" "$DEV/Image" "$IMAGE_SHA"`
before the capture arguments. Use the isolated xHCI emulator described
below with the ARM64 development kernel that accepts an external initrd
and command line. Allow 4 GiB of available RAM and use sfdisk with
4096-byte sector support. The VM uses a read-only synthetic GPT disk
with no filesystems, network or Uke Type-C controller. A VM-only
service checks that the backup device policy permits reading the disk
and the named misc and userdata devices while denying direct access
to an unrelated extended partition. The check also requires the USB
refusal, the skipped transfer and a kernel restart request in order.

The temporary service requests a normal reboot on successful transfer,
failure or startup timeout. Only use it from a one-time RAM boot with a
verified return path. Never install it in a boot slot. The VM test does
not establish that the real bootloader will return to Fedora.

With forced built-in initramfs and command line, a one-time RAM boot
needs a separate kernel link with both members and the flags printed by
`stage-fedora-backup.sh`. Keep the host key on the PC. Keep the device
key and all derived objects in private temporary memory. Never include
them in a distributable image, RPM or build cache.

### Measure a recovery partition for the selected slot

On an unprivileged x86_64 Linux PC, use a private 0600 file named
`recovery_a.img` or `recovery_b.img` and the SHA-256 of a separate
read of that whole partition. Use the same slot for measurement and
the subsequent signing request. Allow 1 GiB free.

```bash
boot/android17/penguin/recovery-prefix.sh b "$PRIVATE/recovery_b.img" \
    "$PARTITION_SHA256" "$NEW_MEASUREMENT"
(cd "$NEW_MEASUREMENT" && sha256sum --strict -c SHA256SUMS)
RECOVERY_PREFIX="$NEW_MEASUREMENT/recovery.prefix"
RECOVERY_SHA=$(jq -er .prefix_sha256 "$NEW_MEASUREMENT/measurement.json")
```

The measurement checks the full copy, Android boot magic and the
in-place SHA-256 hash descriptor before extracting the original boot
image. It supports a single recovery hash with zero flags and a
4 KiB-aligned prefix. An unsigned footer can prove consistency only.
Keep both the source and measured files private. Check again after any
recovery change. The boot chain uses the prefix bytes without importing
recovery build properties or changing the installed recovery.

### Standalone root signing request

The offline signer accepts the measured prefix of the **existing**
recovery for the target slot. It includes its digest without packaging
the recovery. Use the child output from `sign-framework.sh`, a separate
RSA-4096 public root key, the actual child key length and independently
approved rollback indexes. Verify the current device floors, recovery,
key identities, slot and all input digests before authorizing signing.
Do not infer these values from a VM or an older slot capture.

```bash
args=("$V4_DIR" "$SUPER_DIR" "$DTBO" "$GEOMETRY" "$RECOVERY_PREFIX" \
      "$CHILD_DIR" "$ROOT_PUBLIC_PEM" "$ROOT_INDEX" "$CHILD_INDEX" b "$CHILD_BITS")
"$pg/sign-standalone.sh" "${args[@]}" "$REQUEST_DIR"
# Only after independent review of request.txt
"$pg/sign-standalone.sh" "${args[@]}" "$REVIEWED_SHA256" "$ROOT_HELPER" "$SIGNED_DIR"
```

The first invocation produces a request without calling a signer. The
second reconstructs it from disk, compares its SHA-256 digest, then
checks the returned signature, child chain at location 1 and referenced
partitions. Keep the results separate from shared-kernel deliveries.
An offline signature does not establish a safe installation layout.

### Factory ZIP assembly

Use `fastboot-archive.sh` only for a dedicated Android layout with
independently checked recovery and separate Android data. Pass the
approved SHA-256 of the signed directory's SHA256SUMS and the approved
SHA-256 of the root public key in AVB binary form. The assembler writes
a ZIP64 file, verifies its member list and compares all contents after
extraction. No command here accesses the tablet.

To replay the same signed pair on QEMU, first check the chain, then
provide the signing outputs after `--super`. Use the selected slot's
measured recovery prefix. The example targets B. For A, change the
slot argument and omit `--slot-b`. Use the matching factory super in
both cases. Keep signing keys outside the guest. The test checks the
AVB structures before handing their combined length and SHA-256 to
init. The virtual partitions retain the original zero padding.

```bash
tests/boot-dispatch/android17-penguin-factory.sh "$SIGNED_DIR" "$SIGNED_PIN" \
    "$ROOT_KEY_PIN" b "$GEOMETRY" "$RECOVERY_PREFIX"
tests/boot-dispatch/android17-penguin-init.sh --standalone \
    --boot-chain "$DTBO" "$GEOMETRY" --full --super "$SUPER_DIR" \
    --factory-avb "$SIGNED_DIR" "$SIGNED_PIN" "$ROOT_KEY_PIN" "$RECOVERY_PREFIX" \
    --slot-b --framework "$PRODUCT_OUT" "$dev" "$MODULES" "$PRODUCT_OUT/ramdisk/init" \
    "$fstab" "$INSPECTOR" "$V4_DIR" "$NEW_LOGS"
```

```bash
"$pg/fastboot-archive.sh" "$V4_DIR" "$SUPER_DIR" "$DTBO" "$GEOMETRY" \
    "$RECOVERY_PREFIX" "$SIGNED_DIR" "$SIGNED_PIN" "$ROOT_KEY_PIN" b "$NEW_ZIP"
```

The archive targets the specified current slot and replaces the entire
super device. It contains no erase command, userdata, metadata, recovery,
firmware or bootloader image. Fastboot cannot infer the ownership of an
existing userdata filesystem. Never apply this archive on a Fedora data
layout. Use a separate signed shared-kernel cohort for dual boot.

On a Fedora development PC, use the transport test below to rehearse
the archive with the installed fastboot client. It needs Bubblewrap,
a C++20 compiler and at least 15 GiB free in TMPDIR. The test runs
inside a private network namespace without access to USB or host block
devices. The simulated bootloader discards all received bytes.

```bash
tests/boot-dispatch/android17-penguin-fastboot.sh "$NEW_ZIP" "$ZIP_SHA256" "$GEOMETRY" b
```

The update client can issue set_active for the current slot before
sending super, even when the archive itself contains only flash commands.
Treat that operation as a change to boot metadata. A successful replay
checks command targets and order. Physical partition writes, retry
counters and subsequent Android startup require independent verification.

### Factory images with the Uke block device paths

The optional PC machine presents a USB mass storage disk through a
virtual xHCI controller at guest address 0x1d84000. The Linux SCSI
driver exposes the disk as sda. Android can use the existing GPT and
partition labels in the signed vendor image. The test creates a
scratch GPT with disposable auxiliary filesystems. It has no access
to physical data, calibration or keys.

Use the signed Fedora 46 qemu-11.2.0-0.1.rc0.fc46 source RPM and a
new directory. The preparation tool verifies the Fedora signature,
source tarball and machine definition before and after the change.
The machine uses two 8 MiB virtual flash banks. Its single MMIO
transport is reserved for xHCI. Other transport counts are rejected.
Keep this development emulator separate from the system emulator.

The upstream QEMU configure process uses its bundled Python build
tools to generate the AArch64 target and Meson build files. Keep
these on the x86_64 PC. Provide Ninja, Meson, GLib development
headers, zlib, libfdt and upstream QEMU's offline build dependencies.

```bash
tests/boot-dispatch/android17-penguin-machine.sh "$QEMU_SRPM" "$NEW_MACHINE"
(
    cd "$NEW_MACHINE/build"
    ../source/configure --target-list=aarch64-softmmu --without-default-features \
        --enable-tcg --enable-fdt=system --disable-werror --disable-download \
        --disable-docs --disable-tools --disable-guest-agent --disable-debug-info \
        --disable-plugins --disable-strip --disable-lto
    ninja -j8 qemu-system-aarch64
)
export QEMU_SYSTEM_AARCH64="$NEW_MACHINE/build/qemu-system-aarch64"
```

In the signed QEMU command above, add `--factory-soc` immediately
after `"$RECOVERY_PREFIX"`. The test checks the machine layout before
creating a guest disk. It checks the matching AVB pair, seven logical
images, six auxiliary mounts and Boot Control registration with
SELinux enforcing. A separate VirtIO PCI device supplies entropy.
The empty DSP filesystem uses the vendor's root directory label.
The guest provides a zeroed 32 KiB SSD partition for listener startup.
The test checks the QTEE module, the signed early-init script, the
ordered list of 25 system and display modules and the readiness wait.
The test requires a checkpoint query followed by the request to
mount encrypted userdata. This does not establish that the mount
completed. The transport cannot exercise Qualcomm ICE, the physical
UFS logical units or the tablet's secure world.

To test 4096-byte guest sectors, pass `--factory-4k` immediately after
`--factory-soc`. This keeps the single virtual disk. Alternatively, pass
`--factory-split` in the same position to model the Uke disk names
with six consecutive SCSI units on one virtual USB controller. The
three intermediate units are empty. The split test uses one virtual
CPU to reduce races in SCSI disk discovery and checks the observed
disk names against the logical unit numbers. On the other three units the
test places metadata, super and userdata on sda, the boot partitions
and firmware fixtures on sde and the empty persist fixture on sdf.
The PC needs sfdisk with explicit 4096-byte sector support, mkfs.fat,
mkfs.f2fs and the emulator's usb-bot and scsi-hd devices.

Both options use an empty 64 MiB F2FS metadata filesystem and 512 MiB
of scratch userdata. The split test preserves the partition numbers
used for discovery while assigning synthetic offsets. Keep these
fixtures on the PC. The tests never read physical partition contents.

For a separate negative test, append `--expect-ext4-rejection` immediately
after `--factory-split`. This runs only the signed guest, with an empty
64 MiB ext4 metadata volume. The expected result is rejection by the
F2FS-only first stage, followed by a failed encrypted data mount in
vold. The test requires both errors and rejects a successful metadata
or data mount. Run the normal split test separately to check the
supported filesystem and incorrect AVB digest.

### Observing a USB handoff

Run the PC observer with the existing authenticated tablet SSH helper.
The helper must accept a command argument and pass stdin to the remote
shell. The tablet needs Bash, jq, lsblk and systemd. Use the same
geometry JSON as the standalone builder.

```bash
observer=tests/boot-dispatch/android17-penguin-usb.sh
bash "$observer" --fedora "$SSH_HELPER" "$GEOMETRY"
```

The read-only check verifies the registered bootloader mode, its
device tree link to the PMK8550 provider and the two PMIC input devices.
It reports Fedora root ownership, reboot authorization and USB state.
The Type-C partner, USB power, data role and gadget binding are separate
signals. A charging cable or an unbound gadget can leave data unconfirmed.
The `tablet-host-hub` result means the tablet is acting as USB host with
a removable hub on its own controller. Connect a data cable directly
between tablet and PC, then repeat the check before any boot transition.
Enumeration in Fedora alone cannot identify a particular PC.
A challenge requires interactive authorization. Use
`--wait` in place of `--fedora` before a separately authorized transition
to observe Fastboot for up to 180 seconds. The PC matches the boot
identity, checks the Uke product, slot, snapshot status and bootability
with getvar, then exits. It never requests a reboot or sends an image.
An early boot failure may require physical intervention. A successful
observation does not establish a safe installation layout.

After Fedora has moved to a separate `linux` partition, keep the original
Android geometry JSON. Append the approved Android and Fedora recovery
plan and its previously recorded SHA-256 to the observer command.

```bash
bash "$observer" --fedora "$SSH_HELPER" "$GEOMETRY" "$SPLIT_PLAN" "$PLAN_SHA256"
```

Use the same two additional arguments for `--wait` and for both
`android17-penguin-ram-observe.sh` calls, after the receipt path. The
observer checks the original userdata allocation, the split partition
numbers, offsets, sizes and identities, and the registered super identity.
Only the plan digest is added to the private return receipt. The check
does not authorize a partition change or validate filesystem contents.

### Diskless Senemos startup test

Use a separate private build directory on a filesystem supporting reflinks.
Supply a verified standalone development workspace containing the prepared
tree, launcher and local kernel export, plus the pinned QTEE inputs above.
Use absolute paths and a new tag for each build.

```bash
tag=$(openssl rand -hex 8)
bash "$SENEMOS/boot/android17/penguin/prepare-ram-test.sh" \
    "$STANDALONE" "$QTEE_INPUTS" "$RAM_BUILD" "$tag"
(
    cd "$RAM_BUILD" || exit 1
    sha256sum --strict -c inputs.sha256 || exit 1
    SENEMOS_SOURCE="$PWD/linux" SENEMOS_CONFIG="$PWD/ram.config" \
        SENEMOS_INCREMENTAL=0 ./senemos-derle.sh --image-only
)
bash "$SENEMOS/tests/boot-dispatch/android17-penguin-ram.sh" "$RAM_BUILD" "$NEW_RESULTS"
```

The temporary kernel uses its own command line and embedded PID 1.
The test checks the archive extracted from the raw Image, then boots the
kernel read back from the unsigned v4 container without a virtual disk.
The second guest advertises Uke compatibility but has no secure hardware.
It also supplies a conflicting external initramfs. Both guests must reject
the environment and request a normal restart.

The version query only checks the client interface of tee0. It cannot
establish KeyMint functionality or start Android. The output is for VM
tests only. QEMU bypasses the tablet bootloader, and a failure before
PID 1 starts can still require a manual reset.

### Reading the previous startup after a Fedora return

Run the two-boot check on the PC with the isolated xHCI emulator and a
trusted, read-only 20 GiB Fedora fixture. The fixture uses 4 KiB sectors
and a 7 GiB ext4 partition at 12 GiB. Pin the SHA-256 of that partition
and the RAM container separately. Use a private, reflink-capable filesystem
with at least 48 GiB free. Supply the trusted key database and core RPM
from the shared PenguinOS build.

```bash
tests="$SENEMOS/tests/boot-dispatch"
bash "$tests/android17-penguin-ram-log-test.sh"
QEMU_SYSTEM_AARCH64="$UKE_XHCI_QEMU" bash "$tests/android17-penguin-return.sh" \
    "$RAM_RESULTS" "$RAM_SHA" "$RPMDB" "$CORE_RPM" "$CORE_SHA" \
    "$FEDORA_FIXTURE" "$LINUX_SHA" "$NEW_LOGS"
```

The first VM has no disk. The second uses the same memory file and a
temporary disk with separate Linux and Android partitions. The test
requests Android by default but deliberately leaves the Android images
empty. It checks the selector sequence, one Android probe, the Fedora
root guard and completed Fedora startup. The routing trace is saved
before the journal check so that a logging failure can be distinguished
from a failed return.
The guest must archive the tagged missing-provider result in both the
pstore file and the journal. Only a routing trace and digests are kept.
This cannot establish that tablet firmware preserves RAM across resets.

### Exercise the packaged boot menu on the PC

Use the signed shared core, the Uke QEMU build used for the return
test, and the Fedora ARM64 build sysroot with GCC libraries and
static libc. The standalone development Image and its matching modules
serve as the guest kernel. Supply the reviewed hash of senemos.txt.
The guest uses an external test initramfs. Keep it out of installed
images.

```bash
SENEMOS_ARM64_ROOT="$ARM64_SYSROOT" QEMU_SYSTEM_AARCH64="$UKE_QEMU" \
    tests/boot-dispatch/android17-penguin-menu.sh \
    "$RPMDB" "$CORE_RPM" "$CORE_SHA256" "$SENEMOS_OUTPUT" \
    "$MODULE_TREE" "$SENEMOS_TXT_SHA" "$GEN_INIT_CPIO"
```

The test extracts the ARM64 selector and its libraries from the
shared initramfs. It checks highlighted rows on a 3200 × 2136 virtual
display, volume and power events, the default timeout and the route
when Android is unavailable. A virtual Type B panel and a synthetic
driver link exercise both rows and a tap after a cancelled swipe at
the same coordinates. Three further boots share a disposable
8 MiB disk. They request Android once, consume the request and then
return to the Fedora preference. Only the two settings records, one
request and one update record may change. The test supplies simulated
readiness flags and stops at the selected route. It does not start
either operating system or establish physical input or reset behavior.

For a development run, insert `--source` before the RPM database.
The guest then uses a freshly cross-compiled selector with the libraries
from the signed core. Repeat without this option to test a packaged build.

### Inspect the running Fedora storage and QTEE drivers

Run this read-only check from the PC with the accepted Fedora kernel
release and slot. Supply the SHA-256 values of `config` and the compressed
`qcomtee.ko.zst` from that verified kernel RPM. The SSH helper must accept
`admin /dev/stdin` and run the supplied Bash program on the tablet.

```bash
tests/boot-dispatch/android17-penguin-fedora-storage.sh \
    "$SSH_HELPER" "$RELEASE" "$SLOT" "$CONFIG_SHA256" "$QCOMTEE_ZST_SHA256"
```

The JSON describes the running Fedora kernel, module binding, ICE
capabilities on the actual userdata parent, root role, missing or
ambiguous partition names and metadata type reported by udev. The
`misc` report classifies the command, flags nonzero bytes in the rest
of the bootloader message and checks the Virtual A/B merge record.
The suffix `-with-tail` indicates nonzero bytes after the terminator.
Keep pending requests intact. Investigate any nonempty field or
non-idle merge before a boot change. The check never clears a command
or returns its raw arguments. A successful
observation can still show an unusable layout. If Fedora occupies userdata,
preserve it and stop before any Android installation. The check makes
no key requests and cannot qualify Android KeyMint or authorize a flash.

### Matching a physical RAM test to a Fedora return

Use the same SSH helper as the USB observer. Keep the observation file
private. It contains a per-test device fingerprint, a per-test boot
fingerprint, the kernel release, slot and installed image digest.
Start with a fresh tag and verify the running Fedora RPM's installed
image, the reserved console layout and access to the system journal.

```bash
bash "$tests/android17-penguin-ram-observe.sh" --before \
    "$SSH_HELPER" "$GEOMETRY" "$RAM_BUILD/tag" "$BEFORE"
```

The optional PC wrapper uses the reviewed Uke boot v4 OS word from
the installed Fedora profile. It reruns the diskless tests and compares
every byte outside that word with the VM container. Supply the SHA-256
of the previously checked raw Image and the observation file. A private
loopback peer compares the complete Fastboot payload and checks the
single boot request with both an acknowledgement and a lost response.

```bash
bash "$tests/android17-penguin-ram-package.sh" \
    "$RAM_BUILD" "$IMAGE_SHA" "$BEFORE" "$BEFORE_SHA" "$NEW_PROBE"
bash "$tests/android17-penguin-ram-screen.sh" \
    "$NEW_PROBE" "$PROBE_IMAGE_SHA" "$RAM_BUILD"
```

Use the digest of the packaged ram-probe.img for the screen test.
It reads the virtual 3200 × 2136 SimpleDRM framebuffer and compares
all three messages with the kernel font. The virtual guest has no
secure provider. The test checks the large digit 3, the NO_TEE label
and the delay before restart. The physical display depends on the
bootloader passing a usable framebuffer and the kernel exposing VT1.

When the framebuffer is available the diskless probe displays a large
number for about 15 seconds. Read the number next to SENEMOS RAM TEST.
The tablet then requests a normal reboot. A black screen, automatic
restart or Fastboot acknowledgement alone leaves the result unknown.

| Number | Console result | Meaning |
| --- | --- | --- |
| 1 | QTEE_VERSION_OK | The version query on tee0 reports the expected provider and capabilities. |
| 2 | WRONG_BOARD | The live device tree could not be matched to Uke. |
| 3 | NO_TEE | The device node did not appear within the probe interval. |
| 4 | WRONG_PROVIDER | The provider identity or capabilities differ. |
| 5 | FAILED | An initialization or query step failed. |
| 6 | TIMEOUT | The child did not finish before the deadline. |

Even result 1 only tests the version ioctl. KeyMint, encrypted data
mounts, Android services and graphical startup require separate tests.

The wrapper is unsigned and contains only the temporary kernel and its
embedded diagnostic process. Never flash it. These checks send nothing
to a physical Fastboot endpoint. A transport acknowledgement alone cannot
establish execution. A lost response must not trigger an automatic retry.

After a separately authorized trial, check that a different Fedora boot
returned on the same tablet, image, root and slot. The reader filters
the current boot's systemd-pstore journal on the tablet. If the result
is incomplete, it can report the last observed stage and a fault flag
without exporting console text. Stages before the tagged start cannot
identify a specific attempt. Partial and missing records return failure
and leave the outcome unknown.

```bash
bash "$tests/android17-penguin-ram-observe.sh" --after \
    "$SSH_HELPER" "$GEOMETRY" "$RAM_BUILD/tag" "$BEFORE"
```

## Android userspace

Start with a dedicated clean checkout of the
[PenguinOS manifest](https://github.com/Project-PenguinOS/manifest/tree/0f475831881a4ecf0b451ac96fd0477c1d8fd30a)
using repo v2.75, Git LFS and its celerity upstream. Use the original
1,113-project checkout and record the resolved sources before adding
the device trees. The source host must retain the exact revisions
checked in host.sh. Use a separate checkout for later baselines.

```bash
cd "$ANDROID_ROOT"
repo manifest --no-local-manifests -r > .repo/uke-penguin-upstream.xml
mkdir -p .repo/local_manifests
sed '/extend-project/d' "$SENEMOS/boot/android17/lineage/uke.xml" > .repo/local_manifests/uke.xml
```

Prepare the [private Mesa inputs](../lineage/README.md#graphics-inputs)
at vendor/uke/mesa. Keep the Senemos boot source directories together.
For Qualcomm userspace declarations use only the header directories from
[the Pineapple module sources](https://github.com/caihong-clo/android_kernel_oneplus_sm8650-modules/tree/ab7f2bf99a6fd0c33a675924088935018c8492d5).
Use [Lineage compatibility sources](https://github.com/LineageOS/android_hardware_lineage_compat/tree/f94b92825fe40b51ad03cc000abea3405ed148f4)
for the Wi-Fi Display input and AudioTrack ABIs. On the PC run the following with
both git repositories at those revisions. Copy the three resulting
directories into vendor/uke next to mesa on the private builder.

```bash
"$SENEMOS/boot/android17/penguin/prepare-compat.sh" "$LINUX_SOURCE" "$MODULES" "$COMPAT" "$NEW_DIRECTORY"
```

The following commands add the pinned userspace projects from the
[PenguinOS platform list](https://github.com/Project-PenguinOS/android_vendor_aospa/blob/b82a87cf6a1a0b4aa504719f333858943f7623ee/products/platforms/pineapple.xml).
Skip the reference kernel repository and kernel platform manifests.
Use the dedicated checkout exclusively while the build is running.

```bash
host="$SENEMOS/boot/android17/penguin/host.sh"
"$host" device "$ANDROID_ROOT"
"$host" check "$ANDROID_ROOT"
"$host" build "$ANDROID_ROOT"
```

The first product uses the tablet configuration without GMS. It
runs Android init and framework build targets after checking the
resolved product. For this target the build temporarily substitutes
the generated board file, removes the extra gralloc.default
fallback and maps the two Xiaomi vendor manifests to PenguinOS
namespaces. Both partitions use the ROM FM HIDL variants. The
Xiaomi ONNX library keeps its original filename on ODM. The board
keeps Xiaomi GPS configuration and seccomp files, uses the Soong
firmware mount points and skips the downstream kernel and DLKM rules. The Wi-Fi driver library uses its Soong
definition only.
The Wi-Fi tablet excludes unused Xiaomi phone biometric, Lineage touch and eSIM
source directories. The build restores all originals on exit.
After an unclean shutdown, inspect the paths file under
`.repo/uke-board.*/`. Entries correspond to the numbered original
and generated files, starting at zero. Compare them with the pinned
git revisions and check for local edits before recovery.

The results are private development inputs. They omit the complete
vendor and ODM images, signed boot chain, verification of encrypted
data, rollback checks and hardware qualification. Never flash these
files or point Android userdata at the Fedora root.

### Replace the framework from a Uke target files archive

Use a trusted PenguinOS Android 17 Uke build, with or without GMS.
Keep its original archive digest and the six original Senemos product
manifest files from the build record. The base product must already
contain the Senemos vendor, ODM, graphics runtime and QTEE inputs.
Use new output directories on the same reflink-capable filesystem as
the inputs. Allow 40 GiB of free space for these two steps on the PC.

Use the matching Android host secilc and static libsepol build, including
its headers. The PC also needs avbtool, fec, e2fsprogs, unzip, readelf,
g++ and the tools used by `verify-storage.sh`. Run as an ordinary user.

```bash
pg=boot/android17/penguin
"$pg/import-framework.sh" "$TARGET_FILES_ZIP" "$ARCHIVE_SHA256" "$FRAMEWORK"
(cd "$FRAMEWORK" && sha256sum SHA256SUMS)
(cd "$BASE_PRODUCT" && cat framework.sha256 init.sha256 policy.sha256 \
    vendor.sha256 graphics.sha256 graphics-runtime.sha256 | sha256sum)
export SECILC ANDROID_LIBSEPOL_DIR
"$pg/pair-framework.sh" "$BASE_PRODUCT" "$BASE_PIN" "$FRAMEWORK" "$FRAMEWORK_PIN" "$NEW_PRODUCT"
```

Use the reviewed digest of `SHA256SUMS` for `FRAMEWORK_PIN` and the
recorded digest of the concatenated manifests in that order for
`BASE_PIN`. The importer checks the archive, AVB metadata, FEC and raw
ext4 filesystems. It preserves the filesystem bytes of system, system_ext
and product, rebuilds SHA-256 verity trees and takes both init binaries
from the archive. The original ROM kernel and vendor stay in the archive.

Pairing must reproduce the original binary policy byte for byte before
compiling the new combination. It updates the precompiled policy and
three mapping digests in a private ODM copy, preserves their file labels
and regenerates the ODM footer. It requires the 202604 policy mapping.
Check the new product's manifests and use its init, framework and ODM
together. Regenerate the child signature, boot inputs, logical partition
map and root signature before testing. Check both slot capacities
independently. A single populated Virtual A/B slot provides no evidence
of space for a second copy or for an OTA snapshot.

Run `tests/boot-dispatch/android17-penguin-framework.sh` with `TMPDIR`
on the same type of filesystem to test invalid inputs without a ROM.
These tools only prepare private PC inputs. They do not provision data
partitions or qualify device boot, Google services or certification.

## Local first-stage archive

Use the matching development output and module tree from the kernel
check. Supply Linux's host gen_init_cpio and the Senemos dispatch
inspector. The PC needs the host Rust build tools, cpio, gzip and jq.

```bash
export GEN_INIT_CPIO=/path/to/gen_init_cpio
fstab="$ANDROID_ROOT/device/uke/senemos-storage/first_stage_ramdisk/fstab.qcom"
boot/android17/penguin/first-stage.sh --payload-only "$GEN_INIT_CPIO" \
    "$INSPECTOR" "$SENEMOS_OUTPUT" "$NEW_MODULE_TREE" "$PRODUCT_OUT" \
    "$fstab" "$NEW_ARCHIVE_DIR"
tests/boot-dispatch/android17-penguin-archive.sh "$GEN_INIT_CPIO" \
    "$INSPECTOR" "$SENEMOS_OUTPUT" "$NEW_MODULE_TREE" "$PRODUCT_OUT" "$fstab"
```

The local archive contains Android init, the reviewed fstab and the
first-stage module tree. Keep android-ramdisk.json and SHA256SUMS with
it. Compare kernel Image and config hashes when selecting a tree. Two
development builds can share a release string. The payload-only form
creates no handoff manifest or boot image. Never flash this archive.
The regression test uses temporary keys in tmpfs and requires avbtool.

## First stage from a signed Senemos core

Use the development PC and a signed ARM64 Dev core RPM. Supply an RPM
database that trusts the intended signer and independently verified
SHA-256 values for the RPM and the PenguinOS Android 17 ramdisk init.
The prepared kernel tree must include the module signature checker in
`native-profile/tests` and the upstream signature decoder in `scripts`.
Use the generator, inspector and reviewed fstab from the previous
section. Keep at least 3 GiB available on the output filesystem.

```bash
inputs=("$RPMDB" "$CORE_RPM" "$CORE_SHA256" "$LINUX_SOURCE" \
        "$GEN_INIT_CPIO" "$INSPECTOR" "$PRODUCT_OUT/ramdisk/init" \
        "$INIT_SHA256" "$fstab")
boot/android17/penguin/core-first-stage.sh --inspect "${inputs[@]}" "$REPORT_DIR"
tests/boot-dispatch/android17-penguin-core.sh "${inputs[@]}"
```

Inspection assembles the archive in temporary storage and retains
the receipt and inventories. Check `missing_android_config` in
`android-ramdisk.json`. The builder verifies the 35 early modules,
requires the ICE dependency before UFS and compares the embedded
wrapped-key option with the Fedora boot configuration.

For a matching kernel, omit `--inspect` and use a fresh output directory
to retain the compressed payload. It still requires a matching signed
Android image set, verified AVB handoff and shared initramfs composition.
Never flash a standalone ramdisk. The command leaves the RPM and
installed boot entries unchanged.

For a shared core that already embeds PenguinOS, check the QTEE driver
in the linked boot image on the development PC.

```bash
tests/boot-dispatch/android17-penguin-qtee-linked.sh \
    "$RPMDB" "$CORE_RPM" "$CORE_SHA256" "$LINUX_SOURCE"
```

The check reads the nested Android archive, compares the module with
the signed RPM, checks the platform alias and kernel release, and
verifies the signature against the core's module certificate. It also
rejects a modified module body. Binding to the tablet's TEE and starting
Android security services require separate runtime tests.

To include the system and display modules from the same signed core,
provide the PenguinOS product directory with its raw system.img and
trusted framework.sha256. Install e2fsprogs and e2fsdroid on the PC.

```bash
boot/android17/penguin/core-first-stage.sh --inspect --dlkm "$PRODUCT_OUT" \
    "${inputs[@]}" "$NEW_REPORT"
tests/boot-dispatch/android17-penguin-core.sh --dlkm "$PRODUCT_OUT" "${inputs[@]}"
```

The combined check verifies the dependency order and signatures of all
60 modules before separating the 35 early, 3 system and 22 display
drivers. Each image uses the framework's SELinux contexts. Inspection
retains only the receipts and inventories. Omit `--inspect` with a new
output path to keep the ramdisk, system_dlkm.img and vendor_dlkm.img
together. These raw images still require AVB integration. Do not flash them.

## Signing the PenguinOS framework on the PC

Use a trusted external avbtool signing helper and a public RSA PEM
(2048 or 4096 bits). Obtain the SHA-256 of framework.sha256 from the
approved build record and the SHA-256 of the binary AVB public key
from the signing policy. Supply a positive rollback index qualified
against the device and release history. Do not infer it from a test
build. Keep the private key with the signer.

The helper needs avbtool, OpenSSL, debugfs, jq and Android's host fec
tool from system/extras/verity/fec. It checks each SHA-256 tree and
recomputes the two-root parity before invoking the signer. Allow space
for private copies of the three raw images plus the size of the largest
image and 2 GiB free. Use a fresh
output directory under a trusted parent.

```bash
boot/android17/penguin/sign-framework.sh "$PRODUCT_OUT" "$FRAMEWORK_SHA256" \
    "$PUBLIC_PEM" "$AVBPUBKEY_SHA256" "$ROLLBACK_INDEX" "$SIGNING_HELPER" \
    "$NEW_SIGNED_DIR"
(cd "$NEW_SIGNED_DIR" && sha256sum --strict -c SHA256SUMS)
```

Review child.json and record the verified vbmeta_system.img digest in
the signing record. This child covers system, system_ext and product.
The root must chain vbmeta_system at rollback location 1 with the same
approved key. The child header uses location 0. Root signing, device
trust and vendor coverage still require separate verification.

To test with disposable keys on a PC, use an executable tmpfs at
/dev/shm and a TMPDIR with 12 GB free. This test calls only its own
local signing helper and discards the resulting images.

```bash
tests/boot-dispatch/android17-penguin-child.sh "$PRODUCT_OUT" "$fstab" "$INIT_SHA256"
```

## Shared Senemos build inputs

For the pinned Dev recipe, use the raw framework images, ramdisk init
and system/bin/init from the same product build. Obtain the init and
signed vbmeta_system.img digests from the trusted build and signing
records. The PC helper uses avbtool to check all three hash trees,
checks the device and Android version and prepares a new private input
directory. It prints the SHA256SUMS digest on the last line. Use the
approved value as INPUT_PIN. Keep guest keys and images out of release
builds.

```bash
boot/android17/penguin/prepare-prelink-inputs.sh "$PRODUCT_OUT" "$INIT_SHA256" \
    "$fstab" "$SIGNED_CHILD" "$CHILD_SHA256" "$ROM_INPUTS"
tools/build/prepare-dualboot-inputs.sh --penguin "$ROM_INPUTS" "$INPUT_PIN" \
    "$RPM_TOPDIR" "$NEW_INPUTS"
(cd "$NEW_INPUTS" && sha256sum --strict -c SHA256SUMS)
```

This option changes the source inputs for the existing kernel recipe.
It selects the PenguinOS builder after the compatibility patches run.
The builder uses the newly signed modules and certificate to construct
the Android ramdisk before the final kernel link. The default invocation
keeps the original ROM. The PenguinOS packer reads back the embedded
archive and checks the selector, init, fstab, module controls and child
digest before publishing its signing inputs. These commands leave the
installed boot image unchanged.

### Prepare the provisioning serial port

For the reviewed 7.3.9-4 PenguinOS Dev source tree, prepare this
overlay before refreshing the ROM inputs. Use a private PC workspace,
the signed Fedora ARM64 psmisc 23.7-9.fc45 RPM and the original
Control RPM and key from the source tree. The tool checks the source
and the package signatures. It extracts only fuser from psmisc.
The capture and write profiles use the manual ACM entry point from
Control. The dracut debug helper remains separate.

```bash
tools/build/prepare-penguin-provision.sh "$RPM_TOPDIR" "$PSMISC_RPM" "$OUTPUT"
(cd "$OUTPUT" && sha256sum --strict -c SHA256SUMS)
```

Apply `provision.patch` in a private copy of the matching RPM tree
and put the three source files in its SOURCES directory. The generated
spec supplies `UKE_PROVISION_CONTROL_RPM` and `UKE_PROVISION_FUSER`
only while assembling the boot profiles. Retain the original signed
inputs and license information. Never flash an archive or an unlinked
test image.

For an offline check, use the extracted capture and write archives
from the corresponding signed core. Export `SENEMOS_QEMU` and
`SENEMOS_QEMU_SHA256` for the static ARM64 user emulator. For the
diskless system test, also export `GEN_INIT_CPIO` and supply a
development kernel that accepts an external initramfs.

```bash
tests/boot-dispatch/android17-penguin-provision-acm.sh \
    --boot "$QEMU_SYSTEM_AARCH64" "$QEMU_SHA256" "$IMAGE" "$IMAGE_SHA256" \
    "$OUTPUT" "$CONTROL_RPM" "$CAPTURE_CPIO_GZ" "$WRITE_CPIO_GZ"
```

The guest must refuse an unavailable Type-C port and skip the GPT
service. Verify port ownership and the return path separately on
the tablet before using a provisioning profile.

After the full link, extract the two provisioning images and their
JSON manifests from the verified signed core. Check both embedded
initramfs images without supplying an external filesystem.

```bash
for mode in capture write; do
    tests/boot-dispatch/android17-penguin-provision-linked.sh \
        "$mode" "$PROFILES/provision-$mode.img" \
        "$(jq -er .sha256 "$PROFILES/provision-$mode.json")" \
        "$QEMU_SYSTEM_AARCH64" "$QEMU_SHA256" "$BOOT_IMAGE_CODEC" \
        "$LINUX_SOURCE/scripts/extract-ikconfig"
done
```

### Verify the shared first stage

On a PC with Rust and the RPM build tools, check the staged producer
against the corresponding signed core report. This command needs the
extracted signed modules and public certificate. It discards the boot
fragment and reports any missing Android kernel settings.

```bash
tests/boot-dispatch/android17-penguin-prelink.sh "$STAGED_PRODUCER" \
    "$REPORT_DIR" "$GEN_INIT_CPIO" "$LINUX_SOURCE" "$MODULE_ROOT" \
    "$DER_CERT" "$INSPECTOR" "$ARM64_ADAPTER" "$ROM_INPUTS" "$INPUT_PIN"
```

Check the linked kernel using the signed core RPM and the same inputs.
The command below requires an embedded PenguinOS first stage. Add
`--inspect` before the RPM database to identify a different profile
without accepting it as PenguinOS.

```bash
tests/boot-dispatch/android17-penguin-linked.sh "$RPMDB" "$CORE_RPM" \
    "$CORE_SHA256" "$ROM_INPUTS" "$INPUT_PIN"
```

### Refresh a prepared PenguinOS recipe

For another build of the same device profile, create fresh ROM inputs
as above. Start with the previous PenguinOS RPM tree. Keep the original
tree and input digests for rollback.

```bash
tools/build/refresh-penguin-inputs.sh "$RPM_TOPDIR" "$PRODUCT_OUT" \
    "$ROM_INPUTS" "$INPUT_PIN" "$NEW_INPUTS"
(cd "$NEW_INPUTS" && sha256sum --strict -c SHA256SUMS)
```

The output contains a replacement Source644 archive and a spec patch
for the archive, input manifest and child vbmeta hashes. Review the
changes before applying them in a separate build tree. Rebuild the
kernel locally whenever its embedded Android inputs change.

### Update the logical partition reader in a prepared 7.3.9-8 tree

Use the existing PenguinOS source RPM tree and the reviewed output of
`prepare-dualboot-inputs.sh --penguin`. Set `PREPARED_PIN` to the approved
SHA-256 of its `SHA256SUMS` file. The PC tool checks the prior capture
recipe and applies the same super metadata reader to capture and dispatch.

```bash
tools/build/refresh-penguin-dispatch.sh "$RPM_TOPDIR" "$PREPARED_INPUTS" \
    "$PREPARED_PIN" "$NEW_DISPATCH"
(cd "$NEW_DISPATCH" && sha256sum --strict -c SHA256SUMS)
```

In a separate copy of the source RPM tree, apply `dispatch.patch` and
replace only Sources 5, 6, 643 and 647 with their matching files in
`NEW_DISPATCH`. Preserve file modes. Keep the existing Source644 ROM
and Source653 controllers. Verify the source RPM inventory and rebuild
locally before using any derived images.

### Check the kernel version shown in Settings

The PenguinOS preparation and dispatch refresh tools format the recipe's
existing source epoch with a C-locale weekday in UTC. This keeps the
kernel build time reproducible and lets SettingsLib parse the version
reported by the kernel. No Android property override is needed.

On the development PC, use a JDK with Java 17 support and the matching
PenguinOS frameworks/base Git directory. For a built kernel, extract the
uncompressed ARM64 Image from the verified core RPM and use its file
digest from the signed RPM inventory.

```bash
tests/boot-dispatch/penguin-settings.sh --image "$IMAGE" "$IMAGE_SHA256" \
    "$FRAMEWORKS_BASE_GIT" "$PENGUIN_SPEC" "$KERNEL_RELEASE"
```

For a comparison with an existing kernel, pass the values from
`uname -r` and `uname -v` captured on that device.

```bash
tests/boot-dispatch/penguin-settings.sh "$FRAMEWORKS_BASE_GIT" \
    "$PENGUIN_SPEC" "$KERNEL_RELEASE" "$UTS_VERSION"
```

The comparison prints the observed result separately from the recipe
checks. Confirm the displayed release and detailed version against
`uname -r` and `/proc/version` on the running Android device.

### Prepare shared logical images on the PC

Use the SHA-256 digest of vendor.sha256 from the approved build record
as VENDOR_PIN. The product check requires the raw images, the QTEE
storage report, avbtool, debugfs and Android fec. Allow 20 GiB free
on the temporary filesystem and the destination filesystem.

```bash
tests/boot-dispatch/android17-penguin-logical.sh "$PRODUCT_OUT" \
    "$VENDOR_PIN" "$ROM_INPUTS" "$INPUT_PIN"
boot/android17/penguin/shared-logical.sh "$PRODUCT_OUT" "$VENDOR_PIN" \
    "$ROM_INPUTS" "$INPUT_PIN" "$RPMDB" "$CORE_RPM" "$CORE_SHA256" \
    "$LINUX_SOURCE" "$GEN_INIT_CPIO" "$INSPECTOR" "$NEW_DIRECTORY"
```

The second command checks the embedded first stage in a trusted signed
core and builds both module filesystems from the same core. Keep the
seven logical images, signed framework vbmeta, shared.json and SHA256SUMS
together. This directory has no slot assignment or installation command.
It still needs an authorized root AVB chain, rollback checks, an inactive
slot allocation and verified storage separation before deployment.
Never use the standalone super image for this workflow.

### Verify shared boot images and AVB on the PC

Supply the same signed RPM, trusted local RPM database, prelink inputs
and generator used to verify the linked kernel. BOARD_DIR contains
the pinned Uke dtb and bootconfig from the unpacked vendor boot. DTBO
is the reviewed Uke overlay. The output is an offline test directory.

```bash
boot/android17/penguin/shared-v4.sh "$RPMDB" "$CORE_RPM" "$CORE_SHA256" \
    "$ROM_INPUTS" "$INPUT_PIN" "$GEN_INIT_CPIO" "$BOARD_DIR" "$DTBO" \
    "$GEOMETRY" "$SHARED_V4"
```

The complete 96 MiB boot image stays byte-identical to the signed RPM
payload. The auxiliary images use the embedded PenguinOS init, fstab
and 35 early modules from that kernel. A readback compares the complete
split archive with the embedded files. The shared kernel still starts
its own systemd initramfs. The four detached AVB hashes do not
authorize a device boot.

Supply the SHA-256 of each directory's SHA256SUMS and an independently
measured recovery prefix. Keep the two directories on the same
reflink-capable filesystem. DISPATCHER is the native PC build of
uke-boot-dispatch. Allow 16 GiB free.

```bash
tests/boot-dispatch/android17-penguin-shared-avb.sh \
    "$SHARED_V4" "$SHARED_V4_PIN" "$LOGICAL" "$LOGICAL_PIN" \
    "$RECOVERY_PREFIX" "$RECOVERY_SHA" "$DISPATCHER"
```

This test signs a temporary root, verifies all five boot hashes,
seven logical partitions and the system chain, and checks the
unpadded handoff against the dispatcher. The guest root and its
private key are discarded. The legacy boot header carries the August
2026 compatibility value. The primary AVB boot patch follows the
January 2026 board setting. Neither establishes the device rollback
floor. Do not flash these files or reuse the standalone vendor boot.

### Rehearse a second shared slot

Use two verified shared logical directories and the corresponding
unified-boot-manifest.json files from the signed cores. Supply the
previously recorded SHA-256 of each directory's SHA256SUMS and of each
boot manifest. Both directories must reside on the same reflink-capable
filesystem. Allow 32 GiB free. The test uses lpmake, lpdump, lpunpack,
simg2img and xfs_io on the development PC.

```bash
tests/boot-dispatch/android17-penguin-shared-slots.sh "$GEOMETRY" \
    "$A_LOGICAL" "$A_SUMS_SHA" "$A_BOOT_JSON" "$A_BOOT_SHA" \
    "$B_LOGICAL" "$B_SUMS_SHA" "$B_BOOT_JSON" "$B_BOOT_SHA"
```

The test creates a disposable A-only layout, then adds B without
relocating A. It checks all three metadata tables and extracts the
seven partitions from each slot for byte comparison. Supplying the
same build twice tests capacity and placement only. The trailing
space figure excludes any estimate of OTA snapshot requirements.
No output image is retained. Real installation still requires the
live allocation map, AVB chain, rollback checks and separate OS data.

### Build a shared A/B super image for offline testing

Use the matching shared logical and shared v4 directories for each
slot. Each pin is the previously recorded SHA-256 of that directory's
`SHA256SUMS`. Keep the inputs and the new output on the same
reflink-capable filesystem with at least 40 GiB free. The PC needs
avbtool, lpmake, lpdump, lpunpack and simg2img.

```bash
boot/android17/penguin/shared-super.sh "$GEOMETRY" \
    "$A_LOGICAL" "$A_LOGICAL_PIN" "$A_V4" "$A_V4_PIN" \
    "$B_LOGICAL" "$B_LOGICAL_PIN" "$B_V4" "$B_V4_PIN" "$NEW_DIRECTORY"
(cd "$NEW_DIRECTORY" && sha256sum --strict -c SHA256SUMS)
```

The builder checks both boot and module sets, creates the complete
sparse `super.img`, expands it in temporary storage and compares all
fourteen extracted images with their sources. The output includes the
logical hashes, partition map and both slot identities. The tail size
does not establish space for virtual A/B snapshots. For a disposable
round trip with one build, run the following test.

```bash
tests/boot-dispatch/android17-penguin-shared-super.sh "$GEOMETRY" \
    "$A_LOGICAL" "$A_LOGICAL_PIN" "$A_V4" "$A_V4_PIN"
```

To recheck a retained mirror before a guest test, supply the recorded
SHA-256 of its `SHA256SUMS` and the independently selected signed core
RPM digest. This mode checks the saved bytes and both slot identities
without rebuilding the disk. It requires identical inputs for A and B.

```bash
tests/boot-dispatch/android17-penguin-shared-super.sh "$GEOMETRY" \
    "$A_LOGICAL" "$A_LOGICAL_PIN" "$A_V4" "$A_V4_PIN" \
    --verify "$NEW_DIRECTORY" "$SUPER_PIN" "$CORE_SHA256"
```

### Populate a single shared Android slot

When a framework and its vendor images fit one group but two copies
exceed the physical capacity, select one Android slot explicitly. Supply
the matching shared logical and v4 directories from the same signed
core. Use `a` or `b` for `SLOT`. The default command above continues
to require both sets. A failed two-slot build never switches modes.

```bash
boot/android17/penguin/shared-super.sh --single "$SLOT" "$GEOMETRY" \
    "$LOGICAL" "$LOGICAL_PIN" "$V4" "$V4_PIN" "$NEW_DIRECTORY"
(cd "$NEW_DIRECTORY" && sha256sum SHA256SUMS)
tests/boot-dispatch/android17-penguin-shared-super.sh "$GEOMETRY" \
    "$LOGICAL" "$LOGICAL_PIN" "$V4" "$V4_PIN" \
    --verify-single "$NEW_DIRECTORY" "$SUPER_PIN" "$CORE_SHA256" "$SLOT"
tests/boot-dispatch/android17-penguin-single-layout.sh "$SLOT" "$NEW_DIRECTORY"
```

The second manifest version records one populated slot and an explicit
`empty_slot`. The builder compares the three metadata tables, extracts
all fourteen entries and checks seven empty files and seven byte matches.
The layout check binds the slot declarations to the read-only groups,
physical extents, logical byte counts and digest names. Signing and guest
tests require the populated slot. The empty group offers no Android
rollback image. Fedora still needs separate storage, a verified boot
path and its own recovery. No OTA snapshot allocation is implied.

Before Android handoff, the shared dispatcher checks both super geometry
copies and the selected slot's primary and backup metadata. Every logical
mount in the signed first-stage fstab must have a read-only partition with
aligned linear extents. An empty group makes Android unavailable in that
slot. This check covers metadata only. Android still verifies the contents
with AVB. Exercise the PC fixture with the matching fstab and the verified
sparse super, using `a`, `b` or `both` for the populated slots.

```sh
tests/boot-dispatch/android17-super-admission.sh "$FIXTURE_DISPATCHER" \
    "$FSTAB" "$NEW_DIRECTORY/super.img" "$SLOT"
```

Keep this whole-device super image off the tablet. It replaces both
groups and carries no root AVB authorization. It cannot migrate Fedora
from userdata or provision the selector state partition.

### Review the shared root for one slot

On the PC, start with the measured recovery directory for this slot,
the corresponding shared v4 and logical inputs, and the sparse A/B
super directory. SUPER_PIN and MEASUREMENT_PIN are the independently
reviewed SHA-256 values of the two SHA256SUMS files. Use a private
filesystem with at least 40 GiB free, avbtool, fec, simg2img, lpdump,
lpunpack and OpenSSL. The public root key must be RSA-4096. Supply
positive rollback indexes from the signing policy. The child index
must match the signed framework.

```bash
inputs=("$SUPER" "$SUPER_PIN" "$GEOMETRY" "$SLOT" "$V4" "$LOGICAL"
        "$MEASURED_RECOVERY" "$MEASUREMENT_PIN" "$ROOT_PUBLIC"
        "$ROOT_INDEX" "$CHILD_INDEX")
boot/android17/penguin/sign-shared.sh "${inputs[@]}" "$REQUEST_DIR"
# After independent review of request.txt, repeat with the signing helper.
boot/android17/penguin/sign-shared.sh "${inputs[@]}" \
    "$REVIEWED_SHA256" "$HELPER" "$SIGNED_DIR"
(cd "$SIGNED_DIR" && sha256sum --strict -c SHA256SUMS)
```

The request binds the selected slot to the exact super, its extracted
logical partitions, the measured recovery, boot images, keys and
indexes. Keep the helper and private key outside the checkout. For an
isolated test with a throwaway key and a native PC dispatcher, run

```bash
TMPDIR="$PRIVATE_WORK" tests/boot-dispatch/android17-penguin-shared-sign.sh \
    "$SUPER" "$SUPER_PIN" "$GEOMETRY" "$SLOT" "$V4" "$LOGICAL" \
    "$MEASURED_RECOVERY" "$MEASUREMENT_PIN" "$DISPATCHER"
```

To exercise Fedora fallback with the populated A/B super, append
`--guest "$FEDORA_FIXTURE" "$LINUX_SHA" "$NEW_LOGS"` to this test.
Use the read-only 20 GiB synthetic Fedora disk from the return test,
its 7 GiB root digest, a private reflink-capable workspace with at
least 64 GiB free, and the isolated ARM64 xHCI emulator. Export
`QEMU_SYSTEM_AARCH64` and its independently verified `QEMU_SHA256`.
The guest uses a snapshot of a temporary disk. It must reject the
missing OEM bootloader handoff, select Fedora and finish startup.
This test cannot establish encrypted Android startup on the tablet.

For a separate PC check in the same run, export `UKE_PREPARED_LINUX`
and `UKE_FIXTURE_DISPATCHER`. Use the matching prepared Linux tree and
the x86_64 dispatcher built with `UKE_BOOT_DISPATCH_VM_FIXTURE`.
The check runs the ARM64 selector logic on the PC with the command
line from the shared Image and the test AVB chain. Its output stays
outside the guest.

To exercise the prepared kernel's Uke device-tree transformation on
the PC, export the same two variables and append
`--board "$PRIVATE_LIVE_CAPTURE" "$CAPTURE_SHA256"` to the isolated
signing test. Use an owned mode 0400 or 0600 `uke-abl-v1` observation
and its independently recorded digest. Keep the capture private.
The prepared tree must include the generated ABL overlays, the
ARM64 selector, libfdt sources and the kernel config extractor.

This mode checks the measured SoC against the reviewed vendor DTB,
applies the board overlay and supplies the recorded panel and splash
information. It compares the command line after kernel transformation
with the selector output for both AVB delivery paths. The slot and
verification parameters come from the PC test. Run the guest test
separately. Only a physical boot can verify what the installed
bootloader actually supplies.

The shared offline profile uses one vbmeta_system chain at location 1.
Verify the actual bootloader chain, key trust and rollback policy
independently for each device. The result remains an offline artifact
with no flash authorization. Preserve both Fedora rollback paths and
keep Android storage separate.

### Rehearse replacement and restoration of a Fedora super copy

For a Uke layout with the three original logical volumes
`system_a` (swap), `fedora_esp` and `fedora_boot`, use an offline
Zstandard backup of the complete super partition. Keep this file
private and mode 0600. Provide the independently recorded raw device
SHA-256 and the digest of the shared super build's `SHA256SUMS`.
Use a private, reflink-capable workspace with 40 GiB free.

```bash
TMPDIR="$PRIVATE_WORK" tests/boot-dispatch/android17-penguin-restore-super.sh \
    "$PRIVATE_BACKUP" "$RAW_SHA256" "$SHARED_SUPER_DIR" "$SUMS_SHA256"
```

This PC test checks the original volume extents and types, applies
the expanded image to a disposable file, reads all fourteen logical
entries, checks any declared empty group and restores every byte from
backup. It does not test a
bootloader write or authorize a device installation. Keep recovery
backups separate from releases and source repositories.

## Local system and vendor module images

Use the same development output, verified module tree and raw system
image as the first-stage archive. Install e2fsprogs and e2fsdroid on
the PC. Both images use the framework's platform file contexts.

```bash
boot/android17/penguin/vendor-dlkm.sh --system "$SENEMOS_OUTPUT" \
    "$NEW_MODULE_TREE" "$PRODUCT_OUT" "$NEW_SYSTEM_DLKM"
boot/android17/penguin/vendor-dlkm.sh "$SENEMOS_OUTPUT" \
    "$NEW_MODULE_TREE" "$PRODUCT_OUT" "$NEW_DLKM"
tests/boot-dispatch/android17-penguin-dlkm.sh "$SENEMOS_OUTPUT" \
    "$NEW_MODULE_TREE" "$PRODUCT_OUT"
```

Keep each image with its modules.load, receipt and SHA256SUMS in a
separate directory. The system image must link /system/lib/modules to
/system_dlkm/lib/modules. Neither raw development filesystem has an
AVB footer. Never flash these files. The framework guest uses avbtool
and the Android host fec tool on PATH to append SHA-256 hash trees and
two-root parity to disposable copies. It verifies the original ext4
bytes and the parity and binds both descriptors to the test root.

## ARM64 first-stage guest

Use an isolated PC guest to check the actual ramdisk init against
the generated tablet fstab and matching signed kernel modules. The
test needs the host dispatch inspector, the static ARM64 launcher
built from tests/boot-dispatch/android17-vm-init.cpp and the same host
AVB, bootconfig, partition and filesystem tools as android17-init-vm.sh.
Provide the full firmware-free development directory, a fresh logs
directory and the privately verified product output.

```bash
(cd "$PRODUCT_OUT" && sha256sum -c init.sha256)
tests/boot-dispatch/android17-penguin-init.sh "$SENEMOS_OUTPUT" \
    "$NEW_MODULE_TREE" "$PRODUCT_OUT/ramdisk/init" \
    "$ANDROID_ROOT/device/uke/senemos-storage/first_stage_ramdisk/fstab.qcom" \
    "$INSPECTOR" "$VM_LAUNCHER" "$NEW_LOGS"
```

The guest uses a disposable Linux root and hands PID 1 to Android.
The first stage must load all 35 modules, mount F2FS metadata, verify
seven logical partitions and switch root. The guest uses temporary
keys and empty test filesystems. A mismatched boot digest must prevent
the root switch. The signed case stops at the missing second-stage
executable. Neither case qualifies a complete ROM or physical device.

## Android framework guest

For the next stage, copy the three framework images, both init executables
and the vendor and ODM SELinux files with their original relative paths.
Use the same build for all files and include the three checksum lists.

```bash
(cd "$PRODUCT_OUT" && sha256sum -c framework.sha256 init.sha256 policy.sha256)
tests/boot-dispatch/android17-penguin-init.sh --framework "$PRODUCT_OUT" \
    "$SENEMOS_OUTPUT" "$NEW_MODULE_TREE" "$PRODUCT_OUT/ramdisk/init" \
    "$ANDROID_ROOT/device/uke/senemos-storage/first_stage_ramdisk/fstab.qcom" \
    "$INSPECTOR" "$VM_LAUNCHER" "$NEW_LOGS"
```

This mode needs debugfs, matchpathcon, simg2img for sparse images and
48 GB free on the logs filesystem. It checks the Uke Android 17 identity,
the SystemUI, launcher and Settings APK entries and the policy hashes.
It uses system, system_ext and product from the build, both Senemos
module images and temporary vendor and ODM filesystems that include
the matching SELinux policy. Temporary AVB keys
remain in tmpfs. The test requires enforcing SELinux, second-stage init
and rejection of an invalid boot digest. It does not test graphical login,
encrypted userdata or the board-specific HALs.

To exercise slot B, insert `--slot-b` before `--framework` and choose
a fresh log directory. Both slot B variants need lpdump. The
framework-only virtio case creates a
10.5 GiB sparse super partition and two pairs of 128 KiB vbmeta
partitions. It applies the pinned Xiaomi group limit of 8,317,304,832
bytes, leaves the A partitions empty and requires all seven B mappings.
The partition sizes describe the test fixture. The storage test on
virtio alone uses slot A.

For a separate storage test, add `--storage "$UKE_REFERENCE"` directly
after `--framework "$PRODUCT_OUT"`. Provide the private services and
bootctl directories matching the two VM checksum tables. This adds the
Uke device properties, hardware declarations and Boot Control service to
the temporary vendor and ODM filesystems. The VM uses a blank 512 MiB
userdata partition. It must attempt a no-format mount, report the missing
physical slot information on virtio and wait for the security maintenance
service. The test rejects any successful data mount or formatting request.
It cannot qualify a real slot, KeyMint or a usable Android session.

## Split UFS guest

Use a separate PC development output for this test. Keep the prepared
Senemos Android configuration, including the built-in virtio block driver,
and enable the upstream PCI UFS driver for QEMU. Rebuild the matching
module tree. Never mix modules between local builds with the same release.

```bash
cp "$SENEMOS_CONFIG" "$GUEST_CONFIG"
"$LINUX_SOURCE/scripts/config" --file "$GUEST_CONFIG" --enable SCSI_UFSHCD_PCI
SENEMOS_SOURCE="$LINUX_SOURCE" SENEMOS_CONFIG="$GUEST_CONFIG" ./senemos-derle.sh --image-only
"$SENEMOS/boot/android17/penguin/check-senemos.sh" "$LINUX_SOURCE" \
    "$GUEST_OUTPUT" "$GUEST_MODULE_TREE"
"$SENEMOS/tests/boot-dispatch/android17-penguin-init.sh" \
    --framework "$PRODUCT_OUT" --storage "$UKE_REFERENCE" --ufs \
    "$GUEST_OUTPUT" "$GUEST_MODULE_TREE" "$PRODUCT_OUT/ramdisk/init" \
    "$ANDROID_ROOT/device/uke/senemos-storage/first_stage_ramdisk/fstab.qcom" \
    "$INSPECTOR" "$VM_LAUNCHER" "$NEW_LOGS"
```

This variant requires QEMU UFS, mkfs.fat and sfdisk with 4096-byte sector
support. Export GEN_INIT_CPIO as above and build the static ARM64 launcher
with the target libsodium and zlib development files.

```bash
"$AARCH64_CXX" -std=c++20 -O2 -static -DUKE_VM_PACKED_ANDROID \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    tests/boot-dispatch/android17-vm-init.cpp boot/initramfs/unified-payload.cpp \
    -lsodium -lz -o "$VM_LAUNCHER"
```

The launcher reads the manifest, checks the kernel release and the
selected UFS vbmeta_system partition, verifies the archive, extracts it to tmpfs with the
Senemos adapter code and starts Android there. The guest uses temporary
AVB keys and a test entry point. It does not exercise systemd or the
tablet's bootloader.
It exercises the partition read-only ioctl used by the dispatcher,
closes the original descriptors and checks write refusal for the Fedora
and persist fixtures. The parent LU and userdata must remain writable.
Only the virtio launcher has the kernel's required `linux` GPT
name. On UFS LU 0 the separate `fedora_fixture` partition contains a
synthetic ext4 filesystem labeled UKE_LINUX. This tests preservation of
its contents, not the physical boot selector. Never use a real root or
calibration image in the guest.

On the registered shared boot path, the selector rechecks the Fedora,
userdata and super identities after the menu. Only Android preparation
requests read-only protection on the Fedora and persist partitions.
These kernel flags are scoped to the current boot. They do not protect
against privileged changes to the flags or writes through a whole disk.

The split UFS test defaults to slot A. For slot B, use `--slot-b`
before `--framework` and rebuild the launcher with the command above.
This variant puts the B chain on LU 0 and LU 4, leaves the A vbmeta
partitions blank and rejects a stale A slot selection before loading
Android. Both tests check the failure when a boot UUID selects only LU 4.
With the discovered controller it requires six individual vendor mounts,
Boot Control registration and a checkpoint request for an unconfirmed
slot. The modem, DSP, Bluetooth, persist, qmcs and spunvm filesystems
contain no device firmware or private data.

The test compares the two writable UFS copies before discarding them.
LU 4 must remain unchanged. On LU 0 the signed boot may update F2FS
metadata and must produce the initial Virtual A/B header in misc and
the two FAT16 mounted flags. All other bytes must match, including
Fedora, persist, blank userdata and both GPTs. Failed discovery and
AVB rejection require unchanged disks.

The UFS guest also needs the pinned vendor toolbox from the graphics
reference. The default display service loads the 22 signed modules in
order. To test the PenguinOS vendor.modprobe script with the early-init
trigger and post-fs wait, insert `--vendor-shell "$VENDOR_SH"` after
`--ufs`. Extract bin/sh privately from the same reference vendor image.
Use the offline transport and policy output below as PRODUCT_OUT.
This mode loads the three system modules before the 22 display modules.
The guest checks firmware bytes and labels in the vendor filesystem,
reads back the direct firmware path before module startup and requires
the readiness property before the data checkpoint. The test omits the
rest of Xiaomi init and cannot prove firmware requests from real hardware.

Optionally append `--qtee "$TRANSPORT"` after the UFS options.
Supply the private output of `boot/initramfs/android/prepare-android17-qtee.sh`
and the matching Uke qtee inputs. The guest keeps the PenguinOS compiled
policy. Rebuild the packed launcher above and use a guest kernel with
`CONFIG_FTRACE_SYSCALLS=y`, `CONFIG_HW_RANDOM_VIRTIO=y` and
`CONFIG_PM_WAKELOCKS=y`. The VM
uses QEMU's VirtIO RNG backed by the host's urandom source. The
test checks device selection and event loop creation in Android's
`prng_seeder` after setup. It never logs entropy or socket payloads.
Before Android init, the packed launcher acquires a timed guest wakeup
source, checks its active and inactive states and releases it. This
checks the kernel interface independently of Android credentials,
physical suspend and secure storage.
The test adds a blank 32 KiB synthetic
ssd partition and verifies it remains unchanged. The virtual controller
uses its discovered PCI path for the on-init bootdevice symlink and a
separate UFS name for the Qualcomm Boot Control service.

Only the signed disposable guest traces the listener process. Keep its
console log private. The first process must open the SSD alias and its
startup libraries, switch to UID 1000, read the empty TEE class and exit
without publishing readiness. A second attempt cannot complete a partial
first attempt. The VM cannot establish listener registration, hardware
KeyMint operation or encrypted data access.

## Early graphics guest

Use the UFS and QTEE arguments above with a separate PC guest kernel
built with `CONFIG_DRM_VKMS=y`. Use the offline transport test directory
as `PRODUCT_OUT` and export `SECILC` pointing to Android's host compiler.
The test must reproduce the input policy exactly before adding the
VM-only labels and access rules for `/dev/dri` and `/dev/dri/card0`.
Append the following before the positional arguments.

```bash
--graphics "$GRAPHICS_OUT" "$ALLOCATOR_SUPPORT"
```

Supply the original framework build's `graphics.sha256` and selected
vendor files under `GRAPHICS_OUT`. Use the pinned Android 17 minigbm
test directory for `ALLOCATOR_SUPPORT`. The guest verifies the composer
APEX payload, installs its executable and VINTF declaration on the
temporary vendor filesystem and adjusts the service path for early
startup. It uses four additional Android 17 libraries and the matching
allocator declarations. It starts the allocator, DRM composer and
SurfaceFlinger before the encrypted data request. This tests early
service startup only. It cannot validate the normal APEX lifecycle,
GPU rendering, the physical panel or SystemUI. A SurfaceFlinger abort
while selecting an EGL configuration returns status 3 after the AVB
tests. A missing service lookup, unexpected crash or SELinux denial in
the display path fails the test.

### Virtual display with the software renderer

The optional `--softpipe` argument follows `--graphics GRAPHICS_OUT
ALLOCATOR_SUPPORT`. Use it only with the PC VKMS guest. The test
replaces the four EGL, GLES and Gallium files in the disposable
filesystem after verifying the original graphics build. The Android
product and tablet continue to use their own graphics providers.

Build on Linux x86_64 with the original synchronized Mesa and libdrm
Git objects, Android NDK r28c Linux ZIP, pkg-config, Ninja, GNU patch
and a temporary host environment with Meson 1.9.1, Mako 1.3.10,
MarkupSafe 3.0.4, PLY 3.11, packaging 25.0 and PyYAML 6.0.5. Allow
4 GiB of additional scratch space. No network access is required
once these inputs are available.

```bash
"$SENEMOS/tests/boot-dispatch/android17-penguin-softpipe.sh" \
    "$ANDROID_ROOT" "$NDK_ZIP" "$UKE_REFERENCE" "$NEW_LIBDIR"
"$SENEMOS/tests/boot-dispatch/android17-penguin-minigbm.sh" \
    "$MINIGBM_SOURCE" "$MESA_TEST" "$ANDROID_HEADERS" "$BIONIC" \
    "$ANDROID_RUNTIME" "$NEW_LIBDIR"
(cd "$NEW_LIBDIR" && sha256sum --strict -c softpipe.sha256)
```

The allocator helper reuses the private Android 17 r2 minigbm source,
the prepared Mesa test directory with gbm objects, Android graphics
headers, Bionic sysroot and extracted Android runtime. Use the original
Clang and LLD environment. The helper verifies the original library
before replacing the device selection object. Both EGL and minigbm
release DRM master when opening VKMS so the composer can own it.

Pass `--softpipe "$NEW_LIBDIR"` to `android17-penguin-init.sh`.
The guest adapter checks the DRM driver name before selecting the VKMS
primary node for KMS software rendering. The loader cannot enumerate
a render node on that virtual device. The host exports no Android stub
libraries. Never stage these CPU renderer binaries in a ROM.

The CPU renderer uses the preferred VKMS mode without plane scaling.
The guest compiles shaders on demand. This setting is confined to
the disposable vendor filesystem. The test waits for Android's
`bootanim` service, then queries SurfaceFlinger for an HWC display,
the BootAnimation layer, two presented updates and distinct positive
presentation timestamps. Bounded retries accommodate emulation speed.
The test also matches the service PIDs against selected logcat lines
for the VKMS pipeline, renderer and product animation. Keep the
serial log private. A graphics result does not verify the physical
panel, boot completion, user unlock or the launcher.

The guest also samples the system and main log buffers after the
initial KeyMint wait. Only selected startup phrases and Rust panic
locations are reported between `VM-KEYSTORE` and `VM-KEYSTORE-END`.
The data check fails if Keystore cannot initialize the required TEE
security level, even when the frame checks pass. This guest has no
Qualcomm secure endpoint. It cannot validate hardware-backed keys.

## Private vendor and ODM build

The optional `vendor` command adds the two device image targets to the
framework build. It retains the same kernel exclusions and never requests
boot, vbmeta, userdata, super, DLKM or OTA output. Use it only in the
dedicated private checkout after the normal framework input checks.
Keep the sibling `boot/android17/lineage` and `boot/android17/msm` trees.
Include `android17-storage.sh`, `android17-lineage-storage.awk`,
`uke-android17-display.sha256` and
`evolutionx-uke-20260821-qtee.json` under `boot/initramfs/android`.
Prepare the transport on the PC from the private, verified output of
`boot/initramfs/android/prepare-android17-qtee.sh`. Supply the private
Uke firmware directory containing the qcom subtree named in the display
inventory. Keep the GPU and both panel variants private.

```bash
profile="$SENEMOS/boot/android17/penguin"
bash "$profile/qtee.sh" prepare "$TRANSPORT" "$FIRMWARE" \
    "$ANDROID_ROOT/device/uke/senemos-storage" "$NEW_QTEE_DIRECTORY"
```

Place that small directory at `vendor/uke/qtee` on the private builder.
Regenerate it when changing the vendor module loader. The same vendor
build temporarily selects the Senemos source for Xiaomi's vendor_modprobe
shell module. The reviewed init configuration removes the separate
stock GKI scan. The loader requires both matching DLKM images and
checks /proc/modules before setting vendor.all.modules.ready.
Keep the original directory, credentials and signing keys on the PC.
The directory includes eight transport inputs, the module loader,
five firmware files, Blueprint and SELinux sources and a copy of the
reviewed kernel init script. That copy sets the direct firmware path
before launching the loader. It excludes the reference binary policy, library for
Keymaster 4.1 and all private keys. The selected Xiaomi vendor blobs
must match the existing Uke transport inventory. Soong provides the
Keymaster 4.1 library from the Android hardware interfaces.

```bash
bash "$profile/host.sh" vendor "$ANDROID_ROOT"
cd "$ANDROID_ROOT/out/uke-penguin/target/product/uke"
sha256sum --strict -c init.sha256 framework.sha256 graphics.sha256 graphics-runtime.sha256 policy.sha256 vendor.sha256
```

Keep the files listed in `graphics-runtime.sha256` with the other outputs
when transferring a vendor build. The list includes both allocator AIDL
versions, the minigbm libraries, service definitions and VINTF fragments.
Run `bash "$profile/graphics-runtime.sh" "$PRODUCT_OUT"` to regenerate
the list from the installed vendor tree.

Keep `vendor-storage.json` with the images. The vendor build uses
debugfs and the Android host simg2img tool to check the packaged fstab,
charger mounts and ten pinned init files in raw or sparse ext4 images.
To repeat the vendor build check, run
`bash "$profile/verify-storage.sh" --qtee "$PRODUCT_OUT"` with both
tools and xmllint on PATH. The report includes the observed partition hashes and
`qtee_files` entries for the listener, KeyMint and Gatekeeper services,
libraries, init and ueventd rules, build properties, policy files and
the vendor manifest and KeyMint fragment. The XML checks require the
default Gatekeeper, KeyMint, remote provisioning, shared secret and
secure clock AIDL instances at the device profile versions. They do
not establish runtime service registration or full VINTF compatibility.
Each entry records the packaged SHA-256, mode, owner, group and SELinux
type. The storage-only invocation omits `--qtee` and reports a null
inventory. It cannot qualify the transport. Neither check authorizes
deployment or replaces AVB verification.

Use `vendor` for retries in the same output directory. The framework-only
command rejects device images in its output. A successful device-image
build still requires separate module, signed boot, verified storage,
rollback and tablet qualification. Do not install standalone images.

### Offline transport and policy checks

After the packaged storage check, compare the ARM64 ioctl layouts of
Senemos and the two Android clients. Supply the pinned Uke QTEE 0.4.0
inputs directory with its checksums, the prepared Linux source, Clang,
llvm-objcopy, G++ and the matching host Android libsepol build.

```bash
tests/boot-dispatch/android17-penguin-qtee-abi.sh "$LINUX" "$QTEE_INPUTS" \
    "$PRODUCT_OUT" "$ANDROID_LIBSEPOL_DIR"
```

The PC compares the version, shared memory, object invocation and
callback interfaces and queries the packaged binary policy. The
cross-compiled objects are never executed. Secure firmware and
encrypted storage still require on-device testing.

Use the synchronized Git object store, generated product files and
framework overlay cache from the same completed framework build.
Supply Android's host `secilc` from that source revision and the matching
`bpfmt`, plus G++, checkmodule, checkpolicy, debugfs and the raw
framework images. Set `ANDROID_LIBSEPOL_DIR` to the Android libsepol
source directory containing `include/` and `src/libsepol.a`. Install
mkfs.ext4, e2fsdroid, img2simg and simg2img on the PC. Keep at least
2 GiB available in the temporary directory. The test
requires an exact binary reproduction of the original policy before
compiling the additional rules. It checks TEE discovery, wakeup and
UFS permissions in the binary policy, including isolation from apps.
The vendor checks require the Gatekeeper selector and Android BSG
device labels. Use the resulting directory only with the test guest.

```bash
SECILC="$ANDROID_SECILC" BPFMT="$ANDROID_BPFMT" ANDROID_LIBSEPOL_DIR="$ANDROID_LIBSEPOL_DIR" \
    "$SENEMOS/tests/boot-dispatch/android17-penguin-qtee.sh" \
    "$ANDROID_ROOT" "$PRODUCT_OUT" "$UKE_REFERENCE" "$TRANSPORT" \
    "$FIRMWARE" "$VENDOR_SH" "$NEW_GUEST_DIR"
```

For the split UFS guest, set `PRODUCT_OUT` to the new directory and use
`--ufs --vendor-shell "$VENDOR_SH" --qtee "$TRANSPORT"`. This offline test uses the checked reference
HIDL library, original PenguinOS framework and a newly compiled guest
policy. It also creates temporary ext4 fixtures with the platform and
device file contexts and compares their raw and sparse reports. It
does not build Android vendor or ODM images.

### Check DRM enumeration and device labels

The vendor build temporarily patches the pinned drm_hwcomposer source.
The default search checks primary minors 0 through 63, including nodes
after a gap. Only KMS devices contribute to display port numbering.
Explicit device paths keep their original behavior. Use GNU patch and
unzip on the builder. The build checks the composer in the staged APEX
and compares the APEX with the copy in the vendor filesystem.

Run the enumeration test against the synchronized source store. Supply
the Linux r28c NDK ZIP and put Clang on PATH to compile the full ARM64
translation unit as well. This check does not link the service.

```bash
"$SENEMOS/tests/boot-dispatch/android17-penguin-primary.sh" "$ANDROID_ROOT" "$NDK_ZIP"
```

The vendor build assigns the Android GPU label to the DRM directory
and renderD128. The primary and control devices retain the separate
graphics label. The build temporarily transforms the pinned Qualcomm
file contexts and checks the generated vendor labels.

For Adreno platform discovery, libdrm reads the GPU uevent file and
lists the DRM minor directory. The Uke policy uses the existing
`sysfs_gpu` label for the file and directories under the DRM path.
It leaves device controls and files below the DRM directory unchanged.

On the PC, use the matching Android libsepol headers and static library,
GCC, G++, objcopy and matchpathcon to query the compiled policy. Use
the offline transport test output or a fresh vendor build to check GPU
discovery. The original framework build exercises the denial case.

```bash
"$SENEMOS/tests/boot-dispatch/android17-penguin-render.sh" \
    "$ANDROID_ROOT" "$PRODUCT_OUT" "$ANDROID_LIBSEPOL_DIR"
```

For known framework and offline test inputs this test models the proposed
labels. For a vendor build it requires the actual generated labels.
The test runs the pinned libdrm platform enumeration on a simulated
filesystem with the policy decisions for an ordinary app. It cannot check
live device enumeration, per-ioctl restrictions or GPU operation.
