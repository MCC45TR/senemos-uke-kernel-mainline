# Shared kernel image inputs for AxionOS GMS

This interface targets the 8 December 2026 GMS profile for Uke. It prepares
offline signing inputs. Keep stock Android images, signing credentials,
generated RPMs and all device-specific records outside this repository.

## Build order

1. Build the signed Android init input and prepare the matching system
   partition with the image builder. Retain its independently verified
   `system-prelink.json` digest and the init RPM digest.
2. In the authorized signing environment run
   `boot/image/sign-axion-system-child.sh` with the matching stock child,
   the system prelink directory and digest, the public PEM, trusted AVB
   public key digest and an external signing helper. Record the signed
   child digest through the release process.
3. Compose the current cumulative RPM spec including the matching
   Android source layer. Run `packaging/rpm/kernel/use-axion-gms.sh` with
   that spec, the December stock directory, signed child, independently
   verified child digest, public key digest and system verity root.
   Replace the spec and the two named sources in a fresh copy of the
   cumulative build inputs. The renderer leaves revision selection to the
   cumulative build owner. Retain the source archive digests.
4. Build the shared kernel once. Prepare the matching GMS vendor and ODM
   partitions with that signed core RPM. Only a build with the staged
   module verifier can be paired.
5. Run `boot/image/assemble-axion-gms.sh` with the trusted release record,
   RPM trust database, host boot codec, avbtool, signed kernel core and
   source RPMs, system prelink directory, vendor/ODM directory and an
   unused output path. Allow room for private copies of three images,
   two boot files, a verification workspace and the OS reserve.

## Trusted release record

Supply a single JSON object from the reviewed build and signing records.
Use lower-case hexadecimal SHA-256 strings. Obtain each expected identity
independently of the directory being verified.

| Field | Source |
|---|---|
| schema_version | Integer 1 |
| profile_id | axionos-2.9-20261208-gms-uke |
| fastboot_sha256 | Original GMS fastboot ZIP |
| release_id | Exact unstable kernel release from the signed build |
| core_sha256, srpm_sha256 | Signed kernel RPMs |
| source644_sha256 | Reviewed December kernel input archive |
| vbmeta_system_sha256 | Signed system child |
| avbpubkey_sha256 | Authorized AVB binary public key |
| system_prelink_sha256 | System producer's prelink JSON |
| init_rpm_sha256 | Signed Android init RPM |
| logical_images_sha256 | Vendor and ODM producer's logical image JSON |

The result contains the shared boot signing input, signed system child,
three logical images, matching receipts and checksums. The original
payload and the packaged helper must match the same kernel release and
module inventory. The `pair.json` field `root_avb_signed` remains false.
Root AVB signing, verification of all remaining partitions, safe storage
admission, rollback and hardware qualification are separate steps.

## Compare the AVB handoff

Use a single boot with the reviewed GMS release. Check for device-tree
overrides and conflicting boot properties separately. Preserve only the
selected fields from that boot, in command-line and bootconfig order.

```sh
LC_ALL=C awk -f boot/image/axion-avb-fields.awk /proc/cmdline /proc/bootconfig > fields
```

Check the filter exit status. On a trusted host, supply the authorized
release digests and the observed slot. The image directory must contain
the release's signed `vbmeta.img` and `vbmeta_system.img`. Keep
`axion-avb-signatures.sh` beside both boot metadata tools.

```sh
bash boot/image/verify-axion-avb-handoff.sh /usr/bin/avbtool "$images" \
    "$root_sha256" "$child_sha256" "$root_avbpubkey_sha256" "$child_avbpubkey_sha256" "$slot_suffix" fields
```

The comparison expects the December single-child chain, SHA256_RSA4096,
an unlocked device, orange boot state and enforcing verity mode. If a
public key digest is present it must match the trusted root key. A missing
digest, duplicate field or inconsistent byte count prevents acceptance.
Never generate missing observations from the release inputs. Verify
partition contents, rollback protection, actual first-stage mounts and
the Android services independently. The comparison alone cannot attest
a bootloader, a physical device or an Android boot.

## Audit the common module build

Run this offline check for each new signed core package. Use the trusted
Linux build tree for that package, including its native profile contract
and module signature extractor. Allow space for a local copy of the core
and its extracted modules. Run the separate Image and source RPM check
with the same core digest.

```sh
bash tools/build/audit-axion-module-set.sh "$trust_db" "$core" \
    "$core_sha256" "$linux_tree" "$new_output"
```

The output contains a JSON receipt, the built-in driver paths and a
tab-separated index. Each row contains a compressed RPM member path,
its SHA-256 and any dependency paths. Module signature checks operate
on the decompressed bytes. Match both the core and inventory digests
against the common Image receipt before comparing a vendor inventory.
Matching filenames alone cannot qualify a replacement driver.
