# Uke HWKM and LUKS2

This opt-in profile is for the boot-selected internal UFS partition of the
SM7675 Uke board. It depends on the matching kernel, the initramfs helper
and the matching Control packages. Conversion never changes GPT entries.

## Contract

Use a provisioned AES-XTS-plain64 LUKS2 volume with a 512-bit volume key.
The inner filesystem must be ext4 with the label `UKE_LINUX`. Keep slot 0
for a separately retained recovery key and verify it independently before
enrollment. Slot 1 and token 0 must be unused. Do not enroll a live root
or a volume in use by another writer.

The versioned helper under `/usr/libexec/senemos-uke/<kernel-release>/`
takes `enroll`, `check` or `open`, the canonical selected block path and the
expected LUKS UUID. Enrollment takes a binary recovery key of 32 to 4096
bytes on standard input, including any final newline. It verifies slot 0,
creates slot 1 and verifies the new credential. The `check` command tests
slot 1 without activating a mapping. The `open` command creates `uke-root`.
Never put a recovery credential on the command line or in a boot image.

The kernel uses the UFS profile to generate a wrapped key, prepare it
and derive a software secret. HKDF-SHA256 uses the lower-case UUID as
salt and `uke/hwkm/luks2/slot/v1` as its domain. Only the resulting
32-byte slot credential reaches the private helper. The persistent
`uke-hwkm-v1` token holds the 100-byte wrapped key as lowercase hex.
Changing the LUKS UUID breaks this binding. Preserve a recovery key
and an updated header backup separately from the tablet.


The initramfs requires exactly one of `root=PARTLABEL=userdata` and
`root=PARTLABEL=linux`. An optional `rd.uke.hwkm=<LUKS-UUID>` pins the
encrypted volume. With no pin, plain filesystems still require the
original root guard. A LUKS volume must present the expected token, a
working slot and the correct inner filesystem. A failed unlock stops boot.
The initramfs records the mapper number, physical device number and LUKS
identifier in `/run/uke-hwkm-active` for the installation profile check.

## Offline conversion

Use Storage in Uke Control. New Plasma images offer this page in the first
regular session. Confirm the account password explicitly for slot 0. The
Control prompt requires at least 12 characters. Changing the login password
later leaves this recovery credential unchanged. Keep an independent backup
and the original recovery credential outside the tablet.

Conversion requires compatible bootable A/B kernels, a verified active
slot, ext4 on a single selected UFS partition, external power and at least
80 percent battery. The maintenance helper checks the installed files and
runs the operation in the shutdown ramdisk with swap off. Its private
credential lives only for this operation. Keep power connected until the
next boot. Normal boots use slot 1 automatically.

Decryption also requires a writable external ext4 device labeled
`UKE_RECOVERY` to retain the detached LUKS header during the data shift.
Protect this device and keep it separate. If conversion is interrupted,
use independent recovery media and the recovery password. Preserve any
exported header. Do not format or start a new conversion over a partial
operation. See the [cryptsetup reencryption manual](https://man7.org/linux/man-pages/man8/cryptsetup-reencrypt.8.html).

## Security scope

This provides device binding. It does not authenticate the running OS.
Another kernel running on the same unlocked tablet may also be able to
use the wrapped record. Do not assume that automatic unlock prevents
physical access through an alternate boot. The helper is independent of
KeyMint, DTBO contents and network availability.

## Offline qualification

The installed maintenance tool additionally accepts `trial-enroll`,
`trial-check` and `trial-open` with the loop device path and its LUKS UUID.
These operations use the UFS partition for hardware key operations through
a read-only descriptor. They operate on a dedicated, offline 64 MiB LUKS2
test volume at `/var/tmp/uke-hwkm-trial/volume.luks`. The directory and
single-link file must be owned by root with modes 0700 and 0600. The loop
device must cover that complete file without an offset. Trial activation
uses the name `uke-hwkm-trial`. The initramfs helper excludes trial mode.
