# Senemos GooglebookOS kernel profile

The `GBOS-7.3.6` branch carries the profile and Uke boot changes in the
Senemos repository. A full COPR build can use the cumulative source recipe
and resolved config from the same signed Fedora release.

```sh
bash packaging/rpm/kernel/build-googlebookos-srpm.sh \
  /path/to/signed-fedora.src.rpm /path/to/signed-fedora-core.aarch64.rpm 1 \
  /path/to/srpm-output
```

Build the resulting SRPM for AArch64 in a COPR side repository. The result
contains the kernel Image, Uke DTB, resolved config, module archive, key
certificate, symbol CRCs and source identities under `/usr/share`. Use
these files as boot-image composition inputs.

## Build from a prepared kernel tree

Use the prepared cumulative Uke mainline tree and its resolved Fedora
configuration from the same source revision. Use a dedicated source
checkout for the boot and storage patches and a fresh Kbuild output
directory for configuration and compilation in COPR.

```sh
make googlebookos-prepare KERNEL_SRC=/path/to/prepared-linux
make googlebookos-config KERNEL_SRC=/path/to/prepared-linux \
  FEDORA_CONFIG=/path/to/fedora/.config KERNEL_OUT=/path/to/googlebookos-out
make -j8 googlebookos-build KERNEL_SRC=/path/to/prepared-linux \
  FEDORA_CONFIG=/path/to/fedora/.config KERNEL_OUT=/path/to/googlebookos-out
```

The build produces an ARM64 `Image`, the Uke DTB and matching modules with
the upstream release and `-googlebookos` suffix. The Fedora RPM source worker
uses its existing release plan and boot profile. GooglebookOS uses the
bootloader's command line and an external ramdisk containing Android
`/init`. The Uke ABL patch limits the Fedora root selector to a forced
built-in command line and preserves the board's device-tree setup.
Bootconfig, Binder/BinderFS, SELinux, cgroups and seccomp are
available to that userspace. The optional profile enables userfaultfd for
ART, cgroup BPF and the BPF JIT for networking, and FUSE passthrough for
emulated shared storage. Unprivileged BPF stays disabled by default.
Mica's Android init uses cpuset v1 alongside cgroup v2. The profile keeps
both interfaces available for that layout.
The image build must provide the Uke-specific
`fstab`, init services, SELinux policy, DTBO, early modules and valid AVB
metadata for the selected partition layout.

The profile provides built-in device mapper, dm-verity with FEC, dm-snapshot,
EROFS, ext4, F2FS, fs-verity and fscrypt with inline encryption support.
The dm-default-key and dm-bow patches provide the metadata encryption
and block checkpoint targets used by Android vold. The dm-user patch
provides the kernel interface for Android `snapuserd` snapshots. The
image needs matching fstab, KeyMint policy and key lifecycle. Validate
mixed file and metadata I/O, checkpoint recovery and virtual A/B
snapshot merge on disposable storage before use.

MSM DRM/KMS, PRIME DMA-BUF, sync files and the system DMA heap provide
interfaces for an Android graphics userspace. SurfaceFlinger needs a
compatible Composer HAL, such as AOSP `drm_hwcomposer`, and matching
gralloc and GPU userspace for Uke. Load the matching MSM and panel modules
before starting the composer.

ChromeOS mounts its read-only board configuration from a SquashFS image.
This profile enables zlib and the extended attributes needed by SELinux for
that mount. The signed VirtIO graphics and input modules are available for
disposable VM desktop tests. On the tablet, the fitted display and input
drivers provide those interfaces.

## Stage the first-stage modules

Supply an early module list using Uke module names, one per line. Use the
signed kernel export as the input to the vendor ramdisk staging tool.

```sh
bash boot/image/stage-googlebookos-modules.sh /path/to/verified-kernel-export \
  /path/to/uke-early-module-names /path/to/new-vendor-ramdisk
```

The staged `lib/modules` includes the requested modules and dependency
closure, Android's `modules.load`, and regenerated kmod metadata.
First-stage storage needs Uke's UFS host, PHY and their fitted dependencies.
The Uke early list also stages the signed QTEE module so Android can
discover the normal TEE client before starting KeyMint. The Android
service still needs its own verified device and SELinux authorization.
Select later device providers after their firmware is available.

For an offline first-stage layout check, package the staged modules with the
six read-only Mica EROFS entries. The layout uses `androidboot.hardware=android-desktop`
and the corresponding `first_stage_ramdisk/fstab.android-desktop`.

```sh
bash boot/image/build-googlebookos-first-stage-ramdisk.sh /path/to/verified-kernel-export \
  boot/image/googlebookos-uke-early-modules.list /path/to/mica-fstab /path/to/new-vendor.cpio.gz
```

Pass `--with-metadata` before the kernel export for a data trial with an
existing ext4 `metadata` partition. The ramdisk mounts this partition in
first-stage init and omits automatic formatting. An installable image also
needs a verified Uke fstab for shared partitions, data and firmware, and a
matching AVB chain and logical partition layout.

For first-boot diagnostics, pass `--first-boot-usb STATIC_ARM64_BUSYBOX
ADSP_MANIFEST` after `--with-metadata`. Pass `--first-boot-usb` to the
boot composer as well. The diagnostic entrypoint is selected from the
boot image command line and hands PID 1 to the original Android `/init`
with or without a connected USB host. It uses the Uke Type-C device
role and offers a bounded CDC ACM kernel log without a shell.

## Compose boot images offline

Use the local Mica `init_boot` and an accepted Uke vendor-boot reference.
Supply the Uke-specific vendor ramdisk, bootconfig and command line.
The geometry JSON uses `product: "uke"` and the measured sizes of
both boot, init_boot and vendor_boot slots in its `partitions` object.
The first-stage fixture uses the Uke UFS boot device in
`boot/image/googlebookos-uke.bootconfig` and the `bootconfig` command-line
argument. Verify the effective boot properties after ABL handoff.

```sh
bash boot/image/compose-googlebookos-boot.sh /path/to/verified-kernel-export \
  /path/to/mica-init_boot.img /path/to/uke-vendor_boot-reference.img \
  /path/to/uke-vendor-ramdisk boot/image/googlebookos-uke.bootconfig /path/to/uke-cmdline \
  /path/to/uke-geometry.json /path/to/new-boot-output
```

The output preserves the Uke bootloader's vendor DT selection bundle,
uses the Mica init ramdisk and checks each image against both slot sizes
with AVB footer space. The image builder adds the matching DTBO,
logical partition images and AVB descriptors to complete the cohort.

For a separate disk, derive the boot selector from that disk's measured
GPT. Use the generated file as the `UKE_BOOTCONFIG` input above and pass
the intended slot to the generator. Verify the effective UUID and slot
after the bootloader handoff.

```sh
sfdisk --json /path/to/external-disk.img > external-gpt.json
bash boot/image/googlebookos-external-bootconfig.sh external-gpt.json a > external-a.bootconfig
```

## Test the Uke bootloader handoff in RAM

The RAM probe pairs the verified kernel export with a static AArch64
BusyBox and signed modules. It starts a dedicated PID 1,
reports the kernel release and selected Android boot properties, and
reboots after the capture interval. It mounts procfs, sysfs, devtmpfs
and, when the fitted USB device role is available, configfs. A one-way
USB CDC ACM endpoint repeats the report. The configured console and
kernel log receive each stage marker immediately, along with pstore
when a persistent message device is available. When a framebuffer
console is present, it also shows `UKE_GBOS_RAM stage=pid1` with the
kernel release and the eventual USB handoff result. The v4 envelope
uses the OS version and patch level from the verified Uke Fedora boot image.

```sh
bash packaging/rpm/kernel/build-googlebookos-srpm.sh /path/to/signed-fedora.src.rpm \
  /path/to/signed-fedora-core.aarch64.rpm 2 /path/to/srpm --with-ram-probe

bash boot/image/build-googlebookos-ram-probe.sh --embedded /path/to/verified-kernel-export \
  /path/to/verified-uke-fedora-boot.img /path/to/new-probe-output
```

Build the source RPM in COPR for AArch64. The signed export includes the normal
GooglebookOS kernel and a probe Image with a built-in initramfs and command
line. The embedded probe draws its ADSP firmware manifest from the signed
Fedora emergency boot recipe. It reads the matching OEM modem bank through
the fitted UFS controller in read-only mode and verifies every firmware
file before admitting the PAS module. When the slot is absent, both modem
banks must match the manifest. The probe uses the Uke Fedora boot envelope
with an empty external ramdisk. The normal GooglebookOS Image retains its
external Android payload.
For VM testing with an external ramdisk, use the original form.

```sh
bash boot/image/build-googlebookos-ram-probe.sh /path/to/verified-kernel-export \
  /path/to/verified-static-arm64-busybox /path/to/verified-uke-fedora-boot.img \
  /path/to/new-probe-output
```

Use a connected Uke in unlocked bootloader Fastboot with a known-good
active Fedora boot and its recovery slot. Get the physical port from
`fastboot devices -l` and pass it without its `usb:` prefix. Copy the
probe digest from its verified `SHA256SUMS`.

```sh
bash boot/image/test-googlebookos-ram-fastboot.sh \
  1-2 /path/to/googlebookos-uke-ram-probe.img "$probe_sha256" /path/to/new-observation
```

The test sends one RAM boot request and keeps the USB observer running
through a missing Fastboot response. The probe's USB description is
created by its PID 1 after checking `xiaomi,uke` and the fitted USB role.
The result records probe enumeration followed by Fedora USB enumeration.
The USB configuration string exposes the probe's kernel release,
device role and ADSP firmware verification outcome through host sysfs
after the fitted-board check. If the ADSP firmware is refused, PAS stays
unloaded and the probe can report through an available fitted USB role.
A host with
serial access can also capture the full PID 1 report. Record the Fedora
boot and slot separately on the tablet. Physical Android partition mounts
and userspace need their own subsequent test.

## Modules for this build

Build modules from available source against the same prepared tree, compiler,
configuration and `Module.symvers`. Stage the built-in-tree modules with
Kbuild's `modules_install` and a private `INSTALL_MOD_PATH`. Sign external
modules with a key trusted by the image and stage their dependency closure
with the Uke vendor ramdisk or module partitions. The kernel enforces module
signatures and symbol versions.

The optional profile selects the Binder implementation from the prepared
kernel tree. On trees with Rust Binder and its integrated BinderFS, Kbuild
checks the Rust toolchain with `rustavailable` and uses DWARF for module
symbol versions. The module check reads the corresponding extended ABI
sections against that build's `Module.symvers`.
[Kbuild module versioning](https://docs.kernel.org/kbuild/modules.html#module-versioning)

Stage late modules with separate lists for the system and vendor consumers.
Use kernel module names, one per line. Shared dependencies reside in
`system_dlkm`, and the vendor text index references them through
`/system/lib/modules`. Pass the resulting trees to the Android image build
with the matching system and vendor SELinux file contexts.

```sh
bash boot/image/stage-googlebookos-dlkm.sh /path/to/verified-kernel-export \
  boot/image/googlebookos-uke-system-dlkm.list \
  boot/image/googlebookos-uke-vendor-dlkm.list /path/to/new-dlkm-trees
```

```sh
bash tools/build/check-googlebookos-module.sh /path/to/googlebookos-out \
  /path/to/staging/module.ko
```

This preflight checks the release stamp, signature field and imported symbol
CRCs against `Module.symvers`. Kernel loading verifies signature trust and
remaining loader requirements. [Android GKI KMI](https://source.android.com/docs/core/architecture/kernel/stable-kmi)
applies to the matching Android Common Kernel branch, build and symbol list.
For example, the Nabu port's prebuilt `android16-6.12` module cohort requires
its corresponding GKI kernel. Replace modules on Senemos with upstream
providers or compatible source builds.

## Protected virtualization and TEE

The profile inherits ARM64 KVM from the Senemos configuration and enables
AF_VSOCK and the vhost-vsock device that crosvm uses to reach its guest.
The AArch64 qualification probe reports native protected VM creation,
the Android firmware information ioctl and the vhost-vsock device.
The probe source and a test RPM recipe are available under `tools/build/`
and `packaging/rpm/kernel/`.
Protected mode requires a qualified firmware handoff to EL2, matching pVM
firmware and the guest and VMM interfaces that GooglebookOS uses. Trusty requires
compatible secure firmware and the associated transport and services.
Uke uses its fitted Qualcomm secure firmware and retains its Qualcomm
transport providers. Qualify protected guests and secure applications
against the Uke firmware before enabling either path.

## Track new Linux releases

Base the next GBOS branch on the verified cumulative Uke source for the new
mainline version. Rebuild from that version's signed Fedora SRPM and
configuration. Validate every requested Kconfig value, Uke boot handoff,
the kernel release and signed module dependency closure on each rebase.
Rebuild the vendor ramdisk and DLKM payloads against the new release.
Merge fixes used by both systems into the shared Senemos path after
qualifying the affected Fedora and GooglebookOS behavior.
