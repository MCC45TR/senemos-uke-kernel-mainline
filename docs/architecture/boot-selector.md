# Senemos early boot selector

The kernel boot recipe builds `/usr/libexec/uke-boot-selector` into the initramfs and installs the shared-boot coordinator before `sysroot.mount`. It runs on the `linux` root profile when `/etc/uke-shared-boot.profile` is present. That root-owned file in the verified ramdisk contains `uke-shared-boot-v1` and the exact kernel release on separate lines. The file is identical across devices using the same boot cohort.

The coordinator discovers the registered partition through the live GPT and checks each PARTUUID against its expected label and the physical Uke UFS topology. The Fedora path continues through the existing root guard. For Android, a qualified first-stage adapter is required at `/usr/libexec/uke-android-first-stage`. It must be supplied by the verified ramdisk. The coordinator calls these fixed operations.

```text
uke-android-first-stage probe DATA_DEVICE SUPER_DEVICE KERNEL_RELEASE
uke-android-first-stage prepare DATA_DEVICE SUPER_DEVICE KERNEL_RELEASE /sysroot.android
```

The adapter's read-only probe checks compatibility with the current Android firmware, boot configuration, verified mounts and storage state, including any outstanding resume case. Preparation supplies a mounted tmpfs root with a root-owned `/init`. On success, systemd switches root to that init as PID 1 under the running kernel. A failed preparation leaves normal root mounting blocked. The optional rescue adapter `/usr/libexec/uke-shared-rescue` uses `probe DEVICE RELEASE` and `prepare DEVICE RELEASE /sysroot.rescue` to supply its independently verified root.

`choose` prints a JSON result with `target`, `menu` and `timeout`. `route` makes the same interactive decision and prints just the target name. Both return 3 if every boot path is unavailable. A single available operating system returns immediately. `decide` applies the same selection policy to an explicit cover observation without opening input or display devices.

```text
uke-boot-selector choose PARTUUID FEDORA_READY ANDROID_READY RESCUE_READY
uke-boot-selector decide PARTUUID FEDORA_READY ANDROID_READY RESCUE_READY open|closed|unknown
```

Each readiness argument is `0` or `1`. The coordinator must derive readiness from its verified boot profile, exact partition identity and usable handoff. Mutable selector preferences cannot authorize an operating system. Pass `-` for the PARTUUID on paths with fewer than two operating systems.

With both targets ready, use either volume key to change the selection and
press power briefly to confirm. A zero timeout hides the menu. Cover mode
reads the Uke lid switch without opening the display. An unavailable or
ambiguous lid state uses the configured default. Hold Volume Down when the
selector starts to recall a hidden menu for five seconds. A pending one-time
request takes priority. The shared service runs before the Fedora splash
and sends its diagnostics to the journal.

On a compatible early framebuffer, tap and release a single finger on the
desired entry. This requires an already active direct Uke NT36532 touchscreen
whose axes match the display. For a visible registered menu the initramfs
requests the signed MSM, O82 panel and NT36532 modules in order before
the selector maps the framebuffer. This step is skipped for a hidden menu,
a one-time request, a single available system or serial debugging. If a
driver request fails the selector uses the display and controls already
available. Dragging outside the entry or using multiple fingers cancels the
tap. Lost synchronization disables touch for this menu. Hardware keys remain
available. Without a framebuffer or usable controls, selection proceeds
with the initial target.

## Select a system for the next normal boot

The privileged power menu can request a single Android or Fedora boot using
`next STATE_UUID GENERATION android|fedora|cancel`. Read the current preference
generation from the registered installation. The selector requires a stable
shared update journal matching the running kernel release. This command
does not reboot the device or alter A/B slots. Cancellation is also available
while the release is changing.

The initramfs calls `route-registered STATE_UUID FEDORA_READY ANDROID_READY RESCUE_READY`
after independently probing both systems. This consumes any outstanding
request before the selected operating system takes ownership. A missing
target, changed installation, changed preference or changed update journal
discards the request. The coordinator's normal layout probe is allowed.
Inspection, preview and legacy single-system routes do not consume requests.
Remember-last-successful still applies when enabled.

The optional request occupies one 4096-byte block at offset 512 KiB in
`uke_boot_state`. A failed write cannot restore a different preference or
replace a trial record. Power loss can lose a request. A durable clear must
complete before the requested route is printed.

## State and host interfaces

The state device must be the 4 MiB `uke_boot_state` GPT partition on the Uke UFS controller. Its GPT PARTUUID identifies the installation. Format version 1 stores two 4096-byte records at offsets 0 and 1 MiB. Each contains the PARTUUID, generation, mode, preferences, verified layout probe count and a CRC. The writer holds an exclusive device lock, updates the older copy and synchronizes and verifies it. The reader selects the newest valid record and rejects conflicting records with the same generation.

- After verifying the written GPT and boot payloads, the installer calls `register STATE_UUID FEDORA_UUID USERDATA_UUID SUPER_UUID RESCUE_UUID_OR_DASH`. Source UUIDs are taken from the reviewed installer's `boot_registration` object. This starts with default Fedora, a five-second timeout and a probe count of zero. The runtime uses `registration STATE_UUID` to read the current provisioning record.
- After verifying an active shared installation, the Fedora coordinator calls `publish PARTUUID`. The versioned selector under `/usr/lib/modules/<release>/` exposes read-only preferences in `/run/uke-boot-selector/status`. The record contains the schema tag, PARTUUID, current boot ID, mode, default, timeout, remember flag, closed-cover target and generation, one value per line.
- Uke Control's privileged adapter uses `configure-active GENERATION menu|cover fedora|android SECONDS REMEMBER CLOSED_TARGET`. The selector checks the active boot ID and partition identity, compares the generation under the partition lock and republishes after writing and verifying the state. The timeout is 0–60 seconds and remember is `0` or `1`.
- The coordinator calls `probe-confirmed PARTUUID` once per boot after verifying both targets, up to three durable observations. A Fedora service after local filesystems verifies the real mounted root and updates the last successful entry on a registered boot. On a Fedora-only installation it records three distinct boot IDs for the physical root in its persistent state directory. Android's eventual health adapter calls `boot-confirmed PARTUUID android` after its own acceptance conditions.

Shared activation requires the qualified Android first-stage adapter and its matching boot cohort. The initramfs source package includes the coordinator without enabling a shared profile by default.

For PC provisioning, `tools/boot/boot-state-image.cpp` emits a 4 MiB
state image containing two valid registration records. Supply the
verified GPT PARTUUIDs for the state, Fedora, Android userdata and
Android super partitions, followed by the optional Fedora rescue PARTUUID
or a dash and a new installation UUID. The PC tool writes the image to
standard output. Recheck the disk identity and GPT through the installer
before provisioning the partition.

The PC capture target uses `senemos.boot=provision-v1` and
`rd.systemd.unit=uke-provision-capture.target` in a dedicated initramfs.
`src/boot/provision/stage-capture.sh` installs its ARM64 responder and
units into that initramfs. The target uses the existing Uke CDC ACM
gadget owner and opens the UFS user area read-only. It answers
`GET GPT1\n` with checksummed copies of the protective MBR and both
GPT headers and tables. The PC can also send
`GET ANDROID1 SLOT CHALLENGE SIZES\n` for installed Android verification.
The responder checks the bootloader slot and reads a fixed set of boot
companions and logical images from the selected `super` metadata.
It returns their SHA-256 digests, the challenge, UFS identity and five
GPT region digests. The PC supplies and verifies the exact image lengths
from the release inventory.
The `GET ANDROID2` form also captures the complete `boot`, `vbmeta`
and `vbmeta_system` partitions of that slot. The responder sends each
partition's length and SHA-256 digest before the raw bytes, and rechecks
the slot and GPT before ending the stream. These images form the local
PC boot-chain backup.
After the PC writes or restores the shared boot images, it can send
`GET BOOTCHAIN1 SLOT CHALLENGE BOOT_BYTES VBMETA_BYTES VBMETA_SYSTEM_BYTES\n`.
The capture target reads those three ranges back from the active slot and
returns their digests along with the slot, challenge, UFS identity and GPT
region digests. The PC compares them with the reviewed GPT and the expected
image digests in its completed Fastboot transfer receipt.
The PC installer must pair the captured UFS unit with the originating
Fastboot device before using it for installation.

The provisioning GPT transaction checks the original userdata extent,
Android userdata identity, factory partition records and both GPT
copies. It writes the backup copy first, verifies each synced write
and checks both copies at the end. An explicit resume can continue from
an exact checkpoint of the same transaction. The host fixture tool
rehearses the transaction on a regular file.

### Receive a private Fedora backup on the PC

Use an unprivileged account on the x86_64 Linux PC. The receiver uses
libzstd, OpenSSL and an owned mode 0700 directory on a filesystem that
supports anonymous temporary files and hard links. The input is a single
Zstandard frame containing a complete raw `e2image -ra` stream. Use
an authenticated private transport and a separately verified offline
source. This program reads standard input only. It cannot put the tablet
in recovery or establish that the source was offline.

Verify that the original Fedora root is unmounted and clean with
`e2fsck -fn` before capture. Pin the uncompressed byte length and SHA-256
of the allocated-block stream independently. The digest of a raw device
with stale free blocks can differ. Budget a multiple of 4096 bytes for
all nonzero blocks, additional filesystem overhead, concurrent work and
at least 8 GiB of free space. Use a Zstandard window of at most 64 MiB.

```sh
c++ -std=c++17 -O2 tools/boot/receive-fedora-dualboot.cpp \
  -lzstd -lcrypto -o receive-fedora-dualboot
mkdir -m 0700 "$PRIVATE_BACKUP"
./receive-fedora-dualboot "$BYTES" "$BACKUP_SHA256" "$MAX_NONZERO_BYTES" \
  "$PRIVATE_BACKUP" < "$COMPRESSED_BACKUP"
BACKUP="$PRIVATE_BACKUP/fedora.ext4"
e2fsck -fn "$BACKUP"
```

The receiver checks the declared size, basic ext4 header and digest
by reading back the sparse output. It publishes the file with mode
0400 without replacing an existing entry. A matching digest proves
transfer integrity only. Keep an independent backup and rehearse a
restore before changing partitions. Run
`tests/boot-dispatch/fedora-dualboot-receive.sh` for a synthetic transfer.

### Bind a paired USB backup to the reviewed GPT

For the one-time encrypted serial transfer, build the PC receiver
with OpenSSL, libzstd and zlib. Use a private `UKE-GPT-CAPTURE 1`
file for the Uke userdata disk. Verify the current slot and obtain the
whole packet SHA-256 independently before using it. Inspect the packet
without opening a serial connection.

```sh
c++ -std=c++17 -O2 -DUKE_FEDORA_TLS tools/boot/receive-fedora-dualboot.cpp \
  -lssl -lcrypto -lzstd -lz -o receive-fedora-dualboot
./receive-fedora-dualboot --inspect-gpt "$CAPTURE" "$CAPTURE_SHA256"
```

The receiver validates both GPT copies, the range descriptions and
digests, and the unsplit Android partition roles. It derives the
userdata length and hashes the five raw regions in device order.
The packet digest also covers the capture header. Keep these two
digests distinct. A slot change can change the raw GPT digest even
when the filesystem size stays the same.

For an authorized offline backup with the matching RAM-only pair,
use the validated bidirectional serial device and the private host
directory for that pair. Keep the same space and recovery reserve
as above. Never put the host key in the device image.

```sh
./receive-fedora-dualboot --paired-gpt "$PAIR/host" "$CAPTURE" \
  "$CAPTURE_SHA256" "$MAX_NONZERO_BYTES" "$PRIVATE_BACKUP" <>"$SERIAL"
```

The offline source checks the request against its live GPT before
transmitting filesystem data. On mismatch, recheck the disk and
boot slot and review a fresh capture. A valid packet alone cannot
establish the current bootloader command or authorize repartitioning.
Run `tests/boot-dispatch/fedora-dualboot-pair.sh` on a PC with
4 KiB sector support in sfdisk for a local serial and GPT rehearsal.

### Restore the original Fedora filesystem to a new file

Use the same PC receiver built with `UKE_FEDORA_TLS`, the original
unsplit capture and the digest of the raw backup from the transfer.
Keep the received file in mode 0400. Use a private directory with
space for the nonzero blocks, filesystem overhead and the 8 GiB
recovery reserve. Use a separate physical disk for an independent
backup. A second file on the same disk only tests the procedure.

Measure the restore space on a sealed file before choosing a destination.
The PC reads the full logical image, checks its SHA-256 and runs a
read-only ext4 check. The command needs no tablet or output directory.

```sh
./receive-fedora-dualboot --measure-gpt "$CAPTURE" "$CAPTURE_SHA256" \
    "$PRIVATE_BACKUP/fedora.ext4" "$BACKUP_SHA256"
```

On success, use `restore_nonzero_bytes` for `MAX_NONZERO_BYTES` when
restoring this exact file. It counts every 4 KiB block containing
data. Allow additional space for `reserve_bytes`, filesystem overhead
and concurrent work. The measurement alone does not verify a second
copy or the tablet's current partition layout.

```sh
mkdir -m 0700 "$RESTORE_DIR"
./receive-fedora-dualboot --restore-gpt "$CAPTURE" "$CAPTURE_SHA256" \
    "$PRIVATE_BACKUP/fedora.ext4" "$BACKUP_SHA256" "$MAX_NONZERO_BYTES" "$RESTORE_DIR"
```

This local command derives the original length from the GPT. It
copies every block into a fresh sparse file without cloning extents,
checks the full SHA-256 by readback and runs `/usr/sbin/e2fsck -fn`
before publishing `restored.ext4`. It never overwrites an existing
entry or opens a tablet connection. The GPT determines the size
only. Keep the original pairing and transfer records together.
The restored file contains personal data. Verify the required files
and recovery path separately before any partition change.

### Rehearse migration from a Fedora-only root

Use a private x86_64 Linux PC with e2fsprogs, fuse2fs, fusermount3,
util-linux and jq. Keep an independent, clean and unmounted raw ext4
backup of the entire Fedora root. Pin its SHA-256 and the separate
URE setup plan before processing. Select a compact image size in MiB
that holds the files and filesystem metadata within the planned
`linux` partition. Allow space for the used blocks, the compact copy
and at least 8 GiB of additional free space.

```sh
tools/boot/prepare-fedora-dualboot.sh "$BACKUP" "$BACKUP_SHA256" \
  "$PLAN" "$PLAN_SHA256" "$COMPACT_MIB" "$NEW_OUTPUT"
```

For a verified offline backup already in the exact raw format produced
by `e2image -ra`, append `--reflink` on a filesystem supporting shared
extents. The tool checks the clone against a fresh allocated-block stream
before editing. This avoids allocating a second set of used blocks.
Allow the full compact size, 8 GiB of reserve and space for concurrent
work and temporary filesystem changes. Keep the original backup.

The tool reads regular files as an unprivileged account. It prepares
`linux.ext4` and `copy.json` in a new directory. The copy retains the
Fedora filesystem UUID, root growth policy, private persist mount and
existing SELinux labels. It selects the Linux installation profile
and masks the two userdata-only services. Keep both copies private
and never attach both to a system resolving this UUID.

This command checks the size of the planned partition. It cannot
authorize a GPT change, alter the signed installer payload, validate
the running root classifier or establish backup recoverability.
Verify an independent restore and the separate Android storage,
boot state, signed boot chain and recovery before any device change.

### Prepare an empty Android metadata image for offline testing

On an unprivileged x86_64 Linux PC, provide the Uke partition geometry
and PenguinOS prelink directory with their reviewed SHA-256 digests.
The prelink digest covers its SHA256SUMS file. Use f2fs-tools with
dry-run support, GNU coreutils, util-linux and jq.

```sh
tools/boot/prepare-android-metadata.sh "$GEOMETRY" "$GEOMETRY_SHA256" \
  "$PRELINK" "$PRELINK_SHA256" "$NEW_DIRECTORY"
(cd "$NEW_DIRECTORY" && sha256sum --strict -c SHA256SUMS)
tests/boot-dispatch/android-metadata.sh "$FIXTURE_DISPATCHER" \
  "$GEOMETRY" "$GEOMETRY_SHA256" "$PRELINK" "$PRELINK_SHA256"
```

The tool creates a fresh 64 MiB F2FS filesystem in a regular file,
checks both superblocks and the clean checkpoint, then publishes
`metadata.img`, `metadata.json` and their checksums. The image has a
fresh filesystem identity and contains no previous Android keys.
Use a disposable copy in an offline boot test. Replacing a device's
metadata can permanently prevent access to encrypted Android data.
This command performs no migration or device writes.

### Export a private Linux partition image on the PC

Use the Fedora builder's host `android-sparse` codec with the `compare`
operation. The verified copy directory must remain private (mode 0700).
Supply the recorded digest of `copy.json` and the original setup plan
digest. Use a separate output directory on the same reflink-capable
filesystem. Budget the raw image length, 12 bytes per block, a 28-byte
header and 8 GiB of free space.

Append `--measure` to count complete zero blocks using util-linux
`fallocate --report-holes` on the private clone. The encoder can store
each as a four-byte fill. The tool applies the resulting upper bound
with `prlimit` and retains the 8 GiB reserve. It still compares all
expanded bytes. Set `UKE_FEDORA_REFLINK=1` alongside `UKE_ANDROID_SPARSE`
in the fixture below to exercise shared extents and measured export.

```sh
tools/boot/export-fedora-dualboot.sh "$ANDROID_SPARSE" "$COPY_DIR" \
  "$COPY_JSON_SHA256" "$PLAN_SHA256" "$NEW_OUTPUT"
(cd "$NEW_OUTPUT" && sha256sum --strict -c SHA256SUMS)
```

The tool snapshots the input, checks the Linux profile, runs a
read-only ext4 check and verifies the root UUID, read-only persist mount
and service masks. It compares every decoded block against the snapshot.
Keep `linux.img`, `linux.json` and `SHA256SUMS` private. The
image contains personal files. Never replace a member of a signed ZIP
or point this image at Android userdata.

The PC fixture uses disposable files and requires a host dispatcher
with storage fixture support. Set `UKE_ANDROID_SPARSE` to the absolute
codec path to test export and independent Android decoder readback.

```sh
UKE_ANDROID_SPARSE="$ANDROID_SPARSE" \
  tests/boot-dispatch/fedora-dualboot-copy.sh "$PC_DISPATCHER"
```

For a separate capacity rehearsal, use a private disk-backed
`TMPDIR` with at least 96 GiB available and a pinned geometry file
containing the Uke partition sizes in bytes. The fixture creates a
sparse regular file matching the userdata capacity, shrinks a disposable
Fedora copy to 48 GiB and grows it to 64 GiB. File content is synthetic.
The example sizes do not determine the required capacity of an actual
backup. Allow time for multiple full-length SHA-256 reads.

```sh
TMPDIR="$PRIVATE_WORK" tests/boot-dispatch/fedora-dualboot-copy.sh \
  "$PC_DISPATCHER" --geometry "$GEOMETRY" "$GEOMETRY_SHA256"
```

### Fedora root observation

In the unified Fedora layer, `initrd-root-fs.target` starts
`uke-unified-fedora-root.service` after the root guard and sysroot
mount. With a matching selection, physical block device, ext4 root
and boot slot, it creates `/run/initramfs/uke-fedora-root` as a
root-owned file with mode 0600. It never replaces a previous report.
The report carries the selection fields and `root_filesystem`,
`root_device` (decimal major and minor) and `slot_suffix`.

On unified boots the installed Fedora observation service calls
`uke-install-profile check` from Uke Control 3.83.0 or later.
It requires a successful Linux result and verifies the mounted
partition identity before recording a successful Fedora boot.
Legacy boots still use their explicit PARTLABEL selector.
The report alone never authorizes a slot write or replaces the
shared boot registration.

The boot builder enables the shared profile when supplied with both
`UKE_SHARED_ANDROID_FRAGMENT` and `UKE_SHARED_ANDROID_FRAGMENT_SHA256`.
The latter pins the fragment's `SHA256SUMS` file. The fragment carries the
profile, a static AArch64 adapter, the compressed first-stage archive and
its manifest. The builder verifies the archive's module signatures against
the certificate for the Image it is linking.

The same build can produce the fragment after building its modules. Set
`UKE_SHARED_ANDROID_BUILD_SOURCE` to the checked unified-boot source,
`UKE_SHARED_ANDROID_BUILD_INPUT` to the pinned Android input directory
including `vbmeta_system.img`, and `UKE_SHARED_ANDROID_VBMETA_SHA256` to
that independently obtained child's SHA-256. This flow requires the
reviewed Android device-mapper source and an AArch64 build host. The
build checks the installed modules before producing the archive, then
records the Senemos boot image, module inventory and certificate digests
in `shared-android-build/senemos-boot.json`. It exports the bootloader
compatible image and verifies the embedded Linux configuration and Android
archive in `shared-android-build/final`. The Android AVB signer consumes
that directory. The cohort verifier can then export the three shared
Fastboot images with their verification receipt.

Set `UKE_EXPORT_PROVISIONING_PROFILES=1` on that build to link the
dedicated capture and write profiles from its existing compiled kernel.
The builder emits both Fastboot boot wrappers and their checksums under
`provisioning-images/`. The normal kernel image is linked again using
the original shared-profile configuration after the two exports.

At startup the adapter checks the registered UFS devices, the
wrapped-key ICE profile and the active slot's `vbmeta_system` digest.
The physical disk containing `userdata` must report hardware-wrapped
key support, at least one keyslot, at least 64 data unit number bits
and 4096-byte AES-256-XTS units under `queue/crypto`. The adapter
reads those attributes during probe and preparation. This check does
not provision a key or unlock user data.

Preparation verifies the ramdisk again, stages
Android's root in tmpfs and makes the physical persist device read-only
before handing control to Android init.

The shared build adds `senemos.boot=shared-v1` to the compiled command
line. Senemos retains its root and init arguments and accepts the
recognized Android boot properties from the ABL handoff. The kernel
adds `senemos.android_handoff=valid` only after validating the supplied
properties and their size. The adapter requires both markers. Duplicate
or malformed additional Android properties suppress Android admission
while Fedora retains the same root selection. Bootconfig remains
available through its normal kernel interface, and the adapter compares
any slot suffix supplied by both sources.

Before advertising Android, the adapter requires the active slot's
`boot`, `dtbo`, `init_boot`, `recovery`, `vendor_boot`, `vbmeta` and
`vbmeta_system` partitions and the shared `misc` partition on Uke UFS.
The Uke vendor path also requires the selected slot's `modem`, `dsp`
and `bluetooth` partitions and the shared `qmcs`, `spunvm` and `ssd`
partitions. The selector reads their sysfs identity and geometry only.
Missing or overlapping roles prevent an Android handoff.
Use `androidboot.boot_devices=soc/1d84000.ufshc` and
`androidboot.bootdevice=1d84000.ufshc` for the multi-LU Uke layout.
The first property identifies the controller to Android and the second
provides the vendor init alias. The adapter also recognizes the singular
`androidboot.boot_device` spelling for the controller. If both spellings
are supplied, they must agree.

Android 17 gives `androidboot.boot_part_uuid` precedence over the
controller and limits boot device discovery to one SCSI logical unit.
For a UUID handoff, the lowercase Linux PARTUUID must uniquely match
the active `boot` partition and all required Android partitions must
be on that logical unit. Vendor init still requires the UFS alias to
create `/dev/block/bootdevice`. Any supplied controller must match Uke.
The adapter declines Android on a split layout
with a UUID, even when the controller is also specified. It never edits
the bootloader's partition identity.

The supported Uke layout chains one `vbmeta_system` image from the
root `vbmeta`. Probe and preparation require `androidboot.vbmeta.hash_alg`
to be `sha256`. They compare `androidboot.vbmeta.size` and
`androidboot.vbmeta.digest` against the concatenated root and child
structures, excluding partition padding. Each structure is limited to
8192 bytes. Missing, conflicting or stale values prevent Android
selection. This consistency check complements the separate signature
and child image checks. For offline diagnosis use
`--check-android-avb-handoff ROOT CHILD CMDLINE BOOTCONFIG` with regular
image files and text copies of the two kernel interfaces.

### Compare the active Fedora handoff with an offline capture

On the PC, supply a trusted SSH helper that accepts `admin /dev/stdin`,
the running release and slot, a private directory with full 128 KiB
`vbmeta_SLOT.img` and `vbmeta_system_SLOT.img` captures, their independently
verified SHA-256 values and the native PC dispatcher.

```bash
tests/boot-dispatch/android17-penguin-fedora-handoff.sh \
    "$SSH_HELPER" "$RELEASE" "$SLOT" "$CAPTURE_DIR" \
    "$ROOT_SHA256" "$CHILD_SHA256" "$DISPATCHER"
```

The helper verifies the running slot and both UFS partitions before and
after sampling. It returns per-field comparisons without the raw command
line, bootconfig or device tree. The PC checks the captured AVB header
policy separately. `fields_match` compares the slot, SHA-256 algorithm,
unpadded byte count and digest across cmdline and bootconfig. The chosen
node is diagnostic only. A successful observation can report missing
fields or nonzero flags. It cannot verify signatures, predict a new
bootloader handoff or authorize installation.

## Shared kernel updates

Registration assigns an installation epoch. Two additional 4096-byte records at offsets 2 MiB and 3 MiB in the same partition store the update journal for that epoch. The journal binds each cohort to its physical slot, exact kernel release, full boot image SHA-256 and signed cohort receipt SHA-256.

```text
uke-boot-selector trial-status STATE_UUID
uke-boot-selector trial-seed STATE_UUID RUNNING_COHORT
uke-boot-selector trial-begin STATE_UUID RUNNING_COHORT CANDIDATE_COHORT
uke-boot-selector trial-verified STATE_UUID CANDIDATE_COHORT
uke-boot-selector trial-arm STATE_UUID RUNNING_COHORT CANDIDATE_COHORT
uke-boot-selector trial-health STATE_UUID fedora|android RUNNING_COHORT
uke-boot-selector trial-accepted STATE_UUID RUNNING_COHORT
uke-boot-selector trial-returned STATE_UUID RUNNING_COHORT
```

A cohort argument expands to `a|b RELEASE BOOT_SHA256 RECEIPT_SHA256`. The status reports both cohort identities for recovery, with a null candidate while stable. The writer must read back and verify the inactive cohort before arming it. The journal requires Fedora and Android health from two distinct candidate boots before recording acceptance. The backend verifies the physical slot, Android snapshot status and health evidence before calling the journal. It owns the platform's slot mutation and Android update lease. Slot acceptance is recorded after platform readback. A verified return records the accepted baseline and prevents automatic retry of the failed release.

## Prepare Dev boot inputs on a PC

Use a clean checkout and the extracted 7.3.8-38 Dev source RPM with its
`SOURCES` and `SPECS` directories. Run the following from the repository root.

```sh
tools/build/prepare-dualboot-inputs.sh RPM_TOPDIR NEW_OUTPUT
(cd NEW_OUTPUT && sha256sum --check SHA256SUMS)
```

The tool reads committed selector and dispatcher sources from HEAD. It
checks the original lock, remaps the selector tests to the recipe layout,
checks the updated lock and rehearses the shared Android compatibility
patches. It emits replacement inputs for Source5, Source6, Source643
and Source647, plus a patch for the existing spec. Use all four files
and the patch together. Source647 adds `CONFIG_CPUSETS_V1=y` for
Android 17's `/dev/cpuset` mount and task profiles. It enables the
userspace wakeup interface with a limit of 100 names and garbage
collection for idle names. Fedora can still
use the unified cgroup v2 hierarchy. The original
RPM tree is unchanged. This is source preparation only. It does not
enable a boot target, change the kernel release or sign an Android image.
The pinned Axion inputs remain an Android 16 compatibility profile.

## Android 17 source revisions

Run `tools/build/lock-android17.sh android-17.0.0_r2 NEW_DIRECTORY` to
generate a manifest for a PC checkout. The separate
`android-security-17.0.0_r4` option generates the security branch reference.
Keep the outputs separate. Each invocation downloads only the pinned
manifest and a shallow superproject tree from Android Git. It verifies
the superproject's manifest identity and resolves each project path to
one commit. The result contains `default.xml`, a tab-separated path,
project and commit index, the input revisions and SHA-256 sums.
These are AOSP inputs. A custom Uke ROM still needs its device, product,
vendor and signing inputs.

## Check a candidate first-stage archive

For a registered shared boot, both the probe and preparation inspect the
verified ramdisk before handing over storage. The corresponding offline
command is shown below.

```sh
uke-boot-dispatch --verify-dualboot-android MANIFEST ANDROID_PAYLOAD VBMETA_SYSTEM
```

This profile requires independent Uke F2FS metadata and userdata, wrapped
keys, inline encryption and read-only verified logical system mounts.
Automatic formatting is forbidden. A persist entry must use read-only
ext4 with journal replay and filesystem checks disabled. The older
`--verify-systemd-android` command remains available to inspect reference
images for packaging. Its success alone cannot admit a shared boot.

The manifest binds the compressed archive and child vbmeta digest. The
offline command does not authenticate the manifest itself, inspect the
second-stage vendor filesystem or qualify the device layout. Those checks
remain part of provisioning and signed release verification.

## Check a local Senemos kernel

Run `tools/boot/audit-android-kernel.sh LINUX_SOURCE SENEMOS_OUTPUT both`
on a PC after a local 7.3.x development build. Use `native` for the early
boot path or `hosted` for the Fedora namespace, network and input features.
The checker needs fdtget, modinfo, OpenSSL and the matching Linux source
tools. Set `FDTGET` to select an alternate fdtget executable.

The checker compares the embedded configuration with the build output,
reads the Uke DT compatible strings, checks the selected features, then
verifies the module release and signatures against the local certificate.
Use trusted local build outputs. These checks do not authenticate an RPM
or confirm availability of a module inside the initramfs. The hosted
check covers kernel support for both login sessions and application
windows. It does not install a session or start Android.

## Prepare a Uke Android 17 first stage

The PC tool `boot/initramfs/android/prepare-android17-fragment.sh` accepts
a reviewed API 37 profile, its independent SHA-256 pin and a directory
containing four original files. Use `init_boot.img`, `vbmeta.img` and
`vbmeta_system.img` from the same Uke ROM and the exact
`first_stage_ramdisk/fstab.qcom` from its vendor ramdisk. Do not use
partition dumps with trailing padding in place of the original AVB files.
The [Evolution X reference](https://sourceforge.net/projects/thanick49-s-uke-rom/files/EvolutionX/20260821/)
is for offline inspection only. Supply ROM binaries privately.

Use a trusted build tree containing the Linux module signature decoder
and the matching `native-profile/tests/kernel-module-signatures-contract.sh`.
Extract the verified Senemos core RPM to a new directory. The tool reads
its versioned module tree, module inventory and certificate. Supply the
kernel's gen_init_cpio, a native PC inspector and a static ARM64 adapter
built from the matching shared dispatcher. On a PC with the prepared build
toolchain and lz4 available, run the following from the repository root.

```sh
boot/initramfs/android/prepare-android17-fragment.sh --inspect \
  "$PROFILE" "$PROFILE_SHA256" "$ROM_INPUTS" "$TREE" "$CORE_ROOT" \
  "$RELEASE" "$GEN_INIT_CPIO" "$INSPECTOR" "$ARM64_ADAPTER" "$NEW_OUTPUT"
```

Inspection verifies both AVB signatures, their pinned keys and the
vbmeta_system chain key. It assembles the original Android init with
the reviewed first-stage fstab and matching Senemos modules. Only the
receipt and its checksum are exported. The logical partition hashes
in the receipt describe expected inputs. This operation does not
inspect or authenticate the contents of super.

### Build the matching Android product

Use the original product files in a private build directory. In addition
to the four inputs above, supply `vendor/etc/fstab.qcom`,
`vendor/etc/charger_fw_fstab.qti`, `vendor/etc/init/hw/init.qcom.rc`
and `vendor/etc/init/hw/init.target.rc`. The profile pins the original
files and the expected output. Prepare the storage sources before building
and signing the ROM.

```sh
boot/initramfs/android/android17-storage.sh prepare \
  "$PROFILE" "$PROFILE_SHA256" "$ROM_INPUTS" "$NEW_PRODUCT_SOURCES"
```

Check the resulting SHA256SUMS. Use the files at the listed relative
paths as replacements in the existing product rules. Preserve the
product's UID, GID and SELinux labels. The first-stage and vendor
fstabs must match. The two vendor init scripts retain the early, late
and charger mount actions and omit the reviewed attempts to change
permissions, labels and directories on the read-only persist volume.
Do not redistribute vendor files or run their init commands on the PC.

The [LineageOS product](../../boot/android17/lineage/README.md)
stages its own storage sources during sync and build. Its
`uke-lineage24-v1` policy uses full vendor and ODM paths in
`second_stage.source` and `second_stage.product`. Keep this policy
and the complete file lists when reviewing the final image hashes.

After building, use a new independently reviewed profile with the
finished logical image hashes, matching boot inputs and signed AVB
chain. Put the final unmounted raw ext4 `vendor.img` and `odm.img`
in the input directory. Keep them immutable throughout verification.
Check them on a PC with e2fsprogs.

```sh
boot/initramfs/android/android17-storage.sh verify-images \
  "$PROFILE" "$PROFILE_SHA256" "$ROM_INPUTS" "$NEW_REPORT"
```

This operation reads selected files via debugfs. It requires the
reviewed vendor mount table and rejects alternate fstab suffixes or
an ODM override. The report covers those files and the two image
digests. It does not qualify vendor services, other init imports,
dynamic volume ownership or the live device.

For a separately reviewed ROM with verification enabled, omit
`--inspect` from the first-stage command to prepare a prelink fragment.
This requires zero AVB flags on both images and repeats the logical
image check above. Keep `vendor-storage.json` with the fragment's
build records. The boot coordinator independently checks the selected
slot's root and child headers during probe and preparation. The header
check alone cannot authenticate signatures. Keep the trust chain, ROM
signing, vendor fstab, SELinux, hardware and data qualification steps
in the release process. A prelink fragment is never a flashable image.
Use `UKE_SHARED_ANDROID_FRAGMENT` and `UKE_SHARED_ANDROID_FRAGMENT_SHA256`
(the digest of `fragment/SHA256SUMS`) together in the matching existing
boot recipe. Do not combine a prebuilt fragment with the Axion source
producer or a different module build.

### Prepare the Uke Android 17 display modules

Use the same kernel tree and extracted signed core as the first-stage
producer. Pin the first-stage receipt independently. Run on the PC.

```sh
boot/initramfs/android/prepare-android17-display.sh \
  "$KERNEL_TREE" "$CORE_ROOT" "$ANDROID_RAMDISK_JSON" "$RECEIPT_SHA256" "$NEW_DISPLAY_INPUTS"
```

Check SHA256SUMS and the source evidence class in display.json.
Inspection outputs are for offline development only. The result contains
21 signed modules under `vendor_dlkm/lib/modules/uke-display` and an
Android init file under `vendor/etc/init`. Preserve these paths, the
product's file contexts and root ownership. Install directories as 0755
and files as 0644. Keep the signed module bytes intact.

Use this input set only with a matching Senemos kernel, DT, firmware
and a product providing the vendor toolbox modprobe applet and its
existing vendor_modprobe domain. The post-fs service owns this load
list. Exclude duplicate loaders and incompatible stock kernel modules.
Keep other product module lists separate. Rebuild and verify both logical
images and the AVB chain before considering device use. Driver loading
alone cannot establish hardware binding or graphics HAL compatibility.

### Prepare the Uke Android 17 QTEE inputs

Use the August 2026 Evolution X 12.1 Uke profile only for offline
development. On a PC, prepare a private read-only source tree with
`vendor`, `odm`, `system`, `system_ext` and `product` at its root.
Use the matching files in `evolutionx-uke-20260821-qtee.json`. Vendor
files are relative to `vendor/`, listener files to `vendor/lib64/` and
policy inputs to the tree root. Keep the original listener libraries,
services, permissions and labels available to the product build.

Supply a local Uke Fedora Builder repository containing commit
`bc226cfffe94c0876502e95e9ac7cfaebc6c9ac0`, the signed
`uke-gbos-qtee-android-0.4.0-1.fc46.aarch64.rpm` and its independently
trusted RPM database. The host needs Git, Bash, jq, rpmkeys, rpm2cpio,
cpio, readelf and secilc. Use a new output directory.

```sh
boot/initramfs/android/prepare-android17-qtee.sh \
  "$BUILDER" "$ROM_TREE" "$TRANSPORT_RPM" "$TRUST_DB" "$TEE_OVERLAY"
tests/boot-dispatch/android17-qtee.sh \
  "$BUILDER" "$ROM_TREE" "$TRANSPORT_RPM" "$TRUST_DB"
```

The first command verifies inputs, extracts the transport, requires
listener readiness for KeyMint and Gatekeeper and rebuilds the ODM
policy using mapping 202604 with neverallow checks enabled. Preserve
`SHA256SUMS` and `qtee-provenance.json` privately. The second command
repeats the preparation and checks rejection of mismatched inputs.
These files are build inputs only. A product still needs rebuilt,
correctly labeled partitions, reviewed image digests and a signed AVB
chain. The source ROM remains ineligible for native deployment.

### Combine native Android 17 firmware and policy

Use the same August 2026 private source tree, first-stage receipt,
signed kernel inputs and QTEE overlay. Use only the reviewed Uke
Adreno 732 files and both NT36532 variants. The GPU directory contains
the three `gen71100_*` files. The touch directory contains
`csot/normal.bin`, `tm/normal.bin` and `odm-NOTICE.xml.gz`.
Keep these inputs and the resulting tree private.

```sh
boot/initramfs/android/prepare-android17-native.sh \
  "$KERNEL_TREE" "$CORE_ROOT" "$ANDROID_RAMDISK_JSON" "$RECEIPT_SHA256" \
  "$ROM_TREE" "$TEE_OVERLAY" "$GPU_DIR" "$TOUCH_DIR" "$NEW_NATIVE_INPUTS"
```

Include vendor, vendor_dlkm and ODM together. Preserve root ownership,
file modes and the merged file contexts. Keep the stock policy mapping
digests. The post-fs action sets the kernel firmware search path to
`/vendor/firmware` before loading the display modules. Exclude competing
firmware path setters. Label only the five files in
`uke-android17-display.sha256` with `vendor_uke_display_fw`.
Rebuild the read-only images and verify their labels and AVB chain.
The inherited evidence class in `native.json` still applies. The
inspection profile is unsuitable for installation.

For the offline checks use secilc, matchpathcon, a C++20 compiler and
libsepol development files on the PC. The checker reads the product
policy in memory. It never changes the PC policy.

```sh
c++ -std=c++20 -O2 tests/boot-dispatch/android17-firmware-policy.cpp -lsepol -o "$CHECKER"
tests/boot-dispatch/android17-native.sh "$CHECKER" \
  "$KERNEL_TREE" "$CORE_ROOT" "$ANDROID_RAMDISK_JSON" "$RECEIPT_SHA256" \
  "$ROM_TREE" "$TEE_OVERLAY" "$GPU_DIR" "$TOUCH_DIR"
```

### Native DRM graphics product

Use `boot/android17/msm/product.mk` only in the native Android 17
custom ROM. Put the directory under the device tree, inherit the
fragment from the product and add its `sepolicy` directory to
`BOARD_VENDOR_SEPOLICY_DIRS` in BoardConfig.mk. For example, with
the directory at `device/xiaomi/uke/msm`:

```make
# Product
$(call inherit-product, device/xiaomi/uke/msm/product.mk)

# BoardConfig.mk
BOARD_VENDOR_SEPOLICY_DIRS += device/xiaomi/uke/msm/sepolicy
```

Select a single provider of each default HAL instance. Exclude legacy
QTI composer and allocator modules, their init files, VINTF entries
and conflicting graphics properties. Keep the DRM composer APEX and
its own executable context. Use minigbm's MSM backend with the stable C
mapper. Check the product policy for the DRM nodes, libdrm, Mesa,
the mapper dependencies and the system DMA heap. Preserve the ROM's
display density, orientation, taskbar and system decorations.

The product must provide ARM64 Mesa EGL, GLES and Turnip modules
compatible with minigbm and the installed MSM kernel ABI. To use the
optional pinned provider for an arm64-only build, obtain the Linaro
[vendor archive pinned by Android 17 r2](https://android.googlesource.com/device/linaro/dragonboard/+/refs/tags/android-17.0.0_r2/vendor-package-ver.sh)
and the extracted `usr/share` directory of the verified
`uke-gbos-turnip-android-26.3.1-2.fc46` build. Keep these inputs private.
From the Android source root, prepare an unused destination on the PC.

```sh
mkdir -p vendor/uke
device/xiaomi/uke/msm/prepare-mesa.sh "$LINARO_TGZ" "$TURNIP_SHARE" vendor/uke/mesa
```

Set `UKE_USE_STAGED_MESA := true` before inheriting the fragment. Add
`device/xiaomi/uke/msm/mesa-sepolicy` to `BOARD_VENDOR_SEPOLICY_DIRS`
in BoardConfig.mk and reconcile any existing labels for those paths.
Keep the four Mesa EGL/GLES and Gallium files together. Build the CrOS
gralloc metadata helper, allocator and mapper from the same minigbm
source. Exclude other providers of the selected module names. Preserve
the staged notices and check redistribution terms before distribution.

On the PC, compile `tests/boot-dispatch/android17-mesa.cpp` as an
arm64 Bionic executable with Android 17 hardware, stable C mapper and Vulkan headers,
`libdl` and `libdl_android`. Run the following with a private system
and APEX test layout, generated linker configuration and pinned
graphics and bootctl references.

```sh
tests/boot-dispatch/android17-mesa.sh "$LINARO_TGZ" "$TURNIP_SHARE" \
    "$RUNTIME_ROOT" "$ROM_REFS" "$BIONIC_PROBE"
```

This exercises driver loading in the Android sphal namespace and a
Vulkan instance without a GPU. Append the path to the Android 17
product's extracted vendor directory to exercise the CrOS gralloc
module and the Mapper5 metadata interface. The allocator must fail
before registration in this test because the emulator has no DRM
device. Check native buffer import and presentation on the target
separately. Run
`tests/boot-dispatch/android17-msm.sh "$ANDROID_SOURCE_ROOT"` on the PC
against the Android 17 r2 source interfaces. This compares the Make
selection, HAL declarations, labels and GPU ID. Complete the actual
Soong build and verify the VINTF, compiled SELinux policy, AVB chain,
hardware renderer, physical outputs and input before deployment.

#### Virtual display and buffer sharing

For a diskless PC test, enable `CONFIG_DRM_VKMS=y`,
`CONFIG_CONFIGFS_FS=y` and `CONFIG_DEVTMPFS=y` in the isolated
Senemos VM seed. Keep the default VKMS card enabled. Use the local
ARM64 Image with external initramfs support and the fixed systemd
rdinit path. Keep this configuration out of tablet releases.
Build the same Bionic probe with `-DUKE_VKMS_GUEST` and libdrm UAPI
headers. Build `tests/boot-dispatch/android17-vkms-init.cpp` as a
static ARM64 C++20 executable. Pass the extracted minigbm vendor
tree and the three extra arguments together.

```sh
tests/boot-dispatch/android17-mesa.sh "$LINARO_TGZ" "$TURNIP_SHARE" \
    "$RUNTIME_ROOT" "$ROM_REFS" "$BIONIC_PROBE" "$MINIGBM_VENDOR" \
    "$VM_DEVELOPMENT" "$STATIC_GUEST_INIT" "$GEN_INIT_CPIO"
```

The guest creates a second VKMS card with two connectors and independent
CRTCs. It uses Android gralloc, Mapper5 import, CPU pixel readback and
DMA-BUF transfer to check 640×480 and 800×600 outputs. It checks active
modes and vblank progress while disconnecting and reconnecting the
second output. It has no host graphics or storage passthrough.
Adreno rendering, SurfaceFlinger and physical displays require
separate tests.

### ARM64 first-stage regression

Use `tests/boot-dispatch/android17-init-vm.sh` on an isolated development
PC. This test accepts the pinned 7.3.8-38 core tree and the original Uke
API 37 inputs described above. It also needs the unmodified vmlinuz,
System.map and config from that core, bootconfig, e2fsprogs, f2fs-tools,
lpmake, sfdisk, QEMU system emulation for ARM64 and a private tmpfs.
Build the test entry with a static AArch64 C++ toolchain.

```sh
"$ARM64_CXX" -std=c++20 -O2 -static -s tests/boot-dispatch/android17-vm-init.cpp -o "$VM_INIT"
bash tests/boot-dispatch/android17-init-vm.sh "$ROM_INPUTS" "$TREE" "$CORE_ROOT" \
  "$GEN_INIT_CPIO" "$INSPECTOR" "$ARM64_ADAPTER" "$VM_INIT" "$NEW_LOGS"
```

The guest launcher occupies the fixed rdinit path in a temporary test
archive and executes Android init as PID 1. No display manager, Fedora
root, physical storage or network is attached. All modes check module
loading and missing partitions on slots A and B. With no option, the
last guest checks rejection of blank AVB inputs after mapping seven
empty logical partitions.

For signed storage tests, add one option before `"$ROM_INPUTS"`. These
tests require OpenSSL, AOSP avbtool on the development PC and at least
4 GiB free in /dev/shm. They generate fresh RSA keys in tmpfs, check
both signatures, all seven hash trees and the chained key, then discard
the private keys before starting the guest with that disk. A second
run uses the same disk with a different expected digest. The offline
adapter and Android init must both refuse that handoff.

* `--signed` creates seven test ext4 filesystems. Android must mount
  all seven through dm-verity and switch root. The test root deliberately
  omits the next init executable.
* `--system` requires the original raw `logical/system.img` under the
  input directory. The complete file digest must match the pinned Uke
  profile. Its verity root must match the original signed child image.
  Android must run the ROM's own `/system/bin/init` and enter SELinux
  setup. The six remaining filesystems are fixtures. The vendor fixture
  carries the paired fstab and omits policy, so the expected final
  event is a guest request to restart into recovery.
* `--policy` also needs the twelve original files listed in
  `tests/boot-dispatch/android17-vm-policy.tsv`. Place each file at
  `$ROM_INPUTS/policy/<path from column 3>`, including empty files.
  The test checks each digest and the three mapping digests for the
  precompiled policy. It builds labeled ext4 fixtures and stops when
  the Android init process enters its second stage with SELinux
  enforcing. No graphic session or Android services are tested.
* `--services` adds the files in `android17-vm-services.tsv` under
  `$ROM_INPUTS/services/<path from column 4>`. Keep the bytes of empty
  files unchanged. This test checks 64-bit Zygote configuration import,
  APEX bootstrap, device and framework VINTF parsing, the `vold`
  checkpoint command and the Binder lookup for boot control. It stops
  at discovery of the declared HAL. The fixture has no hardware HAL
  implementation or userdata. It reports incompatible boot claims and
  task profile errors separately from service initialization.
* `--local-services LINUX_SOURCE SENEMOS_OUTPUT` runs the same service
  test with a PC-only `7.3.8-uke-local` kernel. Build the development
  target with `CONFIG_CPUSETS_V1=y`, an empty embedded initramfs and
  external initramfs support. Use `senemos-derle.sh --image-only` with
  the corresponding prepared source and configuration. Only this
  isolated VM target accepts an external archive. Keep the forced
  embedded archive for all device builds. The test still checks the
  pinned core and ROM inputs. It loads a separate archive with 35
  modules from the local build, checks their signatures against its
  build certificate and rejects task profile failures.
* `--local-bootctl LINUX_SOURCE SENEMOS_OUTPUT` extends the local test
  with the private inputs in `android17-vm-bootctl.tsv` under
  `$ROM_INPUTS/bootctl/<path from column 4>`. It adds a blank `misc`
  partition to the disposable GPT. A guest-only init rule points
  `bootdevice` at the observed virtio bus. Its `misc` partition uses
  the vendor policy's `misc_block_device` type. This negative test
  requires AIDL registration, the failed slot query on virtio and
  the completion of `prepareCheckpoint`. Never connect real boot
  devices to this guest or infer slot health from a checkpoint exit.
* `--local-ufs LINUX_SOURCE SENEMOS_OUTPUT` uses the same private inputs
  and a development kernel with built-in PCI host, PCI UFS and SCSI
  disk support. Use QEMU with `ufs` and `ufs-lu` devices and an
  `sfdisk` supporting 4096-byte sectors. The disposable GPTs place
  `metadata`, `misc`, `super` and `vbmeta_system_a` on LU 0 and
  `boot_a` and its companion boot partitions on LU 4. This test
  requires the UUID route to fail on the other unit's missing
  partitions. It then uses the observed controller with the same
  disks, checks the checkpoint request for an unconfirmed virtual
  slot and runs the stale digest test. Neither test marks a slot
  successful or exercises physical boot-LU selection.
* `--local-data LINUX_SOURCE SENEMOS_OUTPUT` adds a blank 512 MiB
  userdata partition to the disposable UFS data unit. Supply the
  matching `bin/hwservicemanager` and `etc/init/hwservicemanager.rc`
  under `$ROM_INPUTS/hardware/system_ext/`. The guest waits for
  the hardware service manager and invokes the vendor late mount.
  This negative test expects a mount request without formatting and
  an unresolved `android.security.maintenance` lookup from vold.
  It does not supply a KeyMint implementation or test a mounted
  encrypted filesystem. Keep the guest disconnected from real
  userdata, secure hardware and host block devices.
* `--local-qtee LINUX_SOURCE SENEMOS_OUTPUT TEE_OVERLAY` extends
  `--local-data` with the prepared vendor and ODM files. For each
  `stock` row in `tests/boot-dispatch/android17-vm-qtee.tsv`, supply
  the original file at `$ROM_INPUTS/qtee/<path from column 5>`.
  The test expects qcomtee module loading, KeyMint startup, a listener
  exit and an unresolved maintenance lookup on a guest without secure
  hardware. A pass establishes only this failure path.
* `--local-graphics LINUX_SOURCE SENEMOS_OUTPUT` extends
  `--local-data` with the original vendor service manager, toolbox,
  allocator, composer, mapper and associated vendor and ODM libraries.
  Supply the pinned files in
  `tests/boot-dispatch/android17-vm-graphics.tsv` under
  `$ROM_INPUTS/graphics/<path from column 4>`. The disposable guest
  loads the 21 signed local display modules from vendor_dlkm at post-fs.
  It checks the exact order and loader exit status, then requests
  the two Qualcomm services and SurfaceFlinger at late-fs before the
  unresolved data mount. It checks their distinct init process IDs,
  vendor Binder startup and an allocator lookup in the expected domain.
  It cannot establish a successful Binder registration, normal service
  order, a rendered frame or any physical display functionality.
* `--local-minigbm LINUX_SOURCE SENEMOS_OUTPUT MINIGBM_STAGE` extends
  `--local-data` with built-in VKMS and the pinned vendor libraries
  from the graphics inputs. Build `tests/boot-dispatch/android17-allocator.cpp`
  as an ARM64 Android C++20 executable with platform and VNDK headers,
  the V2 allocator NDK bindings, libbinder_ndk, libcutils, libnativewindow
  and libc++. Prepare a new private directory on the development PC.

  ```sh
  tests/boot-dispatch/android17-prepare-minigbm.sh \
      "$ROM_POLICY_ROOT" "$MINIGBM_SOURCE" "$VENDOR" "$CLIENT" "$MINIGBM_STAGE"
  "$CHECKER" --minigbm "$MINIGBM_STAGE/precompiled_sepolicy"
  ```

  Supply the pinned ROM partition tree, the Android 17 minigbm source,
  the corresponding vendor output and the client executable. Build
  `CHECKER` from `android17-firmware-policy.cpp`. The VM uses a dedicated
  label for VKMS card 0. Its shell access applies only to this disposable
  guest. The client requires a remote V3 allocator and Mapper5, imports
  two 320×240 RGBA buffers, drops the original handles and reads back
  distinct patterns. This test stops short of SurfaceFlinger composition,
  encrypted data access and physical display operation.
* `--local-composer LINUX_SOURCE SENEMOS_OUTPUT COMPOSER_STAGE` also
  runs a DRM Composer service from the vendor partition. Use the five
  pinned files from `android17-vm-composer.tsv` at the paths in its last
  column under `DRM_INPUTS`. Build `android17-composer.cpp` for ARM64
  with the frozen V5 composer3 NDK bindings, libbinder_ndk and libc++.

  ```sh
  tests/boot-dispatch/android17-prepare-minigbm.sh \
      --composer "$DRM_INPUTS" "$COMPOSER_CLIENT" \
      "$ROM_POLICY_ROOT" "$MINIGBM_SOURCE" "$VENDOR" "$CLIENT" "$COMPOSER_STAGE"
  ```

  The client checks the VINTF declaration, remote interface version,
  hash, batched layer lifecycle and display configuration capabilities.
  It leaves client creation to SurfaceFlinger. The VM checks its process
  startup only. This fixture cannot qualify the production composer APEX,
  frame presentation or a complete Android session.
* `--local-native LINUX_SOURCE SENEMOS_OUTPUT NATIVE_INPUTS` uses both
  sets of private service inputs and the combined overlay. It includes
  the five firmware files and checks their image labels. The guest uses
  the local kernel's own signed modules. An emulated CPU cannot establish
  that the Adreno or touchscreen loaded firmware or that QTEE accepted
  a hardware key.

These tests use isolated VM signing keys. They do not qualify the
production selector, the device bootloader or a complete ROM. Never
include the test entry or any VM disk in deployment inputs.

### Compare Android runtime observations

On the PC, `tools/boot/audit-android17-runtime.sh --observer` emits a
read-only Android shell collector. Use the existing authorized device
observation channel after boot. Preserve its tab-separated standard
output privately. The PC check accepts an independently verified
prelink receipt, the actual slot suffix, the independently calculated
chained vbmeta digest and that observation file, in order.

The check compares the kernel release with both `uname -r` and procfs,
checks Android 17 API 37, the unlocked boot state and encryption
properties, and requires boot completion and selected live processes.
The observation cannot establish transport authenticity, validate a
displayed About screen or acknowledge an A/B slot. Keep separate
physical display, input, power, multi-display and recovery tests.

For a separate post-confirmation check, use `--observer-with-slots`
instead of `--observer` in an authorized Android environment with
the AOSP `bootctl` and `timeout` commands. Require a successful collector
exit. Pass `--require-confirmed-slot` before the four PC arguments.
This checks two slots, the running index and suffix, bootability and
the existing successful flag. Missing commands, denied reads, timeouts
and unconfirmed slots cannot qualify. This check cannot be used to
decide whether to mark a new slot successful.

For the QTEE profile, pair `--observer-with-qtee` with `--require-qtee`.
This includes the confirmed-slot checks. The collector also needs
authorized read access to `service list` and the listener readiness
property. It reports selected service states and five Binder registration
flags without exporting the service list. Missing, ambiguous or timed-out
reads cannot qualify. Test actual key operations, first unlock and
encrypted storage independently.

For a native graphics observation on the same ROM, collect with
`--observer-with-graphics` and pass `--require-graphics COUNT` before
the four PC arguments. Choose the expected physical display count
independently, from 1 to 16. This includes the slot and QTEE checks.
The collector requires authorized access to the two Qualcomm service
states, graphics and framework Binder entries, and
`dumpsys SurfaceFlinger --display-id`. It counts distinct physical
display and hardware composer ID pairs. Virtual displays do not count.
The report omits the IDs and names. Check visible content, touch routing
and actual scanout on each display separately.

For the alternative native DRM product use `--observer-with-msm` and
`--require-msm COUNT`. This retains the same boot, encryption, QTEE,
Binder and physical output requirements. It checks the DRM composer
and minigbm service states, the minigbm, Mesa and Freedreno properties,
and refuses a visible competing Qualcomm service. Service and property
observations cannot prove acceleration or the absence of hidden services.
