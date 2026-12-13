# Uke HWKM and LUKS2

This opt-in profile is for the internal UFS userdata partition of the
SM7675 Uke board. It depends on the matching kernel, the initramfs helper
and a provisioned LUKS2 volume. It has no partitioning or formatting command.

## Contract

Use a provisioned AES-XTS-plain64 LUKS2 volume with a 512-bit volume key.
The inner filesystem must be ext4 with the label `UKE_LINUX`. Keep slot 0
for a separately retained recovery key and verify it independently before
enrollment. Slot 1 and token 0 must be unused. Do not enroll a live root
or a volume in use by another writer.

The versioned helper under `/usr/libexec/senemos-uke/<kernel-release>/`
takes `enroll`, `check` or `open`, the canonical userdata block path and the
expected LUKS UUID. Enrollment takes a binary recovery key of 32 to 4096
bytes on standard input, including any final newline. It verifies slot 0,
creates slot 1 and verifies the new credential. The `check` command tests
slot 1 without activating a mapping. The `open` command creates `uke-root`.
Never put a recovery credential on the command line or in the initramfs.

The kernel uses the UFS profile to generate a wrapped key, prepare it
and derive a software secret. HKDF-SHA256 uses the lower-case UUID as
salt and `uke/hwkm/luks2/slot/v1` as its domain. Only the resulting
32-byte slot credential reaches the private helper. The persistent
`uke-hwkm-v1` token holds the 100-byte wrapped key as lowercase hex.
Changing the LUKS UUID breaks this binding. Preserve a recovery key
and an updated header backup separately from the tablet.

For provisioned images the initramfs selects this path with exactly one
`root=PARTLABEL=userdata` and one `rd.uke.hwkm=<LUKS-UUID>`. Without the
latter selector the stock root guard remains in place. An incompatible
volume, missing hardware service or failed unlock stops the encrypted path.
Use independent recovery media and slot 0 if necessary.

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
