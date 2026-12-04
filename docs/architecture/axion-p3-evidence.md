# AxionOS P3 boot evidence

`boot/image/verify-axion-p3-evidence.sh VERIFIED_UNIFIED_DIR
VERIFIED_AVB_DIR WITNESS_JSON` checks a bounded, local JSON record. Start with
the common boot and complete AVB image set already verified against their
trusted signing keys. Use the signed source-built AxionOS init companion.
The verifier binds the supplied observations to the exact common boot,
AVB receipt and chained vbmeta digest. The capture operator establishes
that the observations came from the fitted device and the same boot.
`--fixture` checks synthetic records and labels the result as a fixture.

## Image cohort verification

Run `boot/image/verify-axion-p3-cohort.sh VERIFIED_BOOT_DIR AVB_DIR
AVB_RECEIPT_SHA256 IMAGE_DIR TRUSTED_PUBLIC_KEY_PEM` before using the
image set for a trial. Use the verified boot directory from the signed
kernel RPM and the AVB receipt digest recorded separately at image
preparation. Supply the public PEM for the approved Android image key.
The image directory can use symlinks to the exact prepared files. It
must contain the common boot as `boot.img`, both vbmeta images, and
every stock or rebuilt partition covered by their descriptors.

The report lists the complete file hashes and the signed AVB chain
digest. The source-built path requires the P3 OTA isolation companion
and the init RPM provenance. It reads the KeyMint preservation setting
from the vendor image using `debugfs` and checks the bytes against the
AVB receipt. Use `--diagnostic` for a retained VM set.
The report covers host image verification. Device storage, recovery,
the active slot, pending OTA state and runtime ADB remain separate
observations.

## Capture with ADB

```sh
bash boot/image/capture-axion-p3-evidence.sh VERIFIED_BOOT_DIR VERIFIED_AVB_DIR \
    COHORT_REPORT FITTED_READBACK APPROVED_ADB_KEY NEW_WITNESS
```

Use the source-built cohort report from image verification. The private
fitted readback is a schema-1 JSON object with `boot_sha256`,
`slot_suffix`, `board_compatible`, `soc_compatible`, `adb_serial`, and
`usb_port`. Take the boot digest and slot from the actual installed
boot readback. Use `adb devices -l` with the native Linux ADB backend
(`ADB_LIBUSB=0`) to read the selected device's `usb:` field. Leave the
device connected to the same host port and close any other ADB session
holding that USB transport before capture.
Run the collector as the ordinary desktop account with USB permissions.

The collector runs three USB sessions on private ADB sockets. Each shell
request uses the transport ID from the row matching the expected serial
and physical USB port.
It uses the already approved key before and after the authorization
test. Leave the unknown key prompt unanswered. On success it saves the
normalized witness only after the offline verifier accepts it. The ADB
serial and raw boot ID stay out of the witness.

## Capture

- Record the two root Device Tree compatible values from the accepted
  Fedora or recovery preflight, and identify the physical USB port for the
  trial. Read the current Android SoC ID with
  `cat /sys/devices/soc0/soc_id`. The fitted Uke uses SoC ID 643.
- Use an isolated host ADB server per key. Find the transport ID on the
  row that matches the expected serial and USB port, and select that ID
  with `adb -t`. For each attempt retain only the USB transport type,
  state, and SHA-256 of an experiment-specific salt plus the same USB port
  path.
  Redact the serial before recording any USB enumeration.
- With the authorized host key, send a fresh 32-character hexadecimal
  challenge to a read-only shell echo. Capture the reply and numeric
  `id -u`. Compute the SHA-256 of the value read from
  `/proc/sys/kernel/random/boot_id` in that shell. Repeat these observations
  after the unauthorized attempt. Use a different challenge on the second
  authorized attempt.
- Use a separate fresh host key for the unauthorized attempt. Observe
  `unauthorized` on that USB port and the explicit `device unauthorized`
  result from a shell attempt. Keep the same Android boot and leave the
  unknown authorization prompt unanswered. Hash each public key as its
  Base64 token followed by a single newline.
- From the authorized shell use `uname -m`, `uname -r`, `getenforce`,
  and `ps -A -o PID,NAME` filtered to PID 1. Use only these named properties
  with `getprop`, without collecting the entire property area.

  ```text
  ro.product.cpu.abi       ro.product.device          ro.product.product.device
  ro.axion.version         ro.boot.slot_suffix        ro.boot.vbmeta.digest
  ro.boot.bootdevice       ro.boot.boot_devices
  ro.boot.vbmeta.device_state                         ro.boot.verifiedbootstate
  ro.boot.veritymode       ro.boot.flash.locked       ro.crypto.metadata.enabled
  ro.crypto.metadata_init_delete_all_keys.enabled
  ro.crypto.state          ro.crypto.type             ro.adb.secure
  ro.debuggable            ro.secure                  sys.usb.state
  sys.usb.configfs         sys.boot_completed         vold.checkpoint_committed
  init.svc.update_engine   init.svc.update_verifier
  ```

- From `/proc/self/mountinfo`, keep the full-root mounts at `/data` and
  `/metadata`, including the block device numbers. Keep the filesystem and
  source fields after the separator and the `rw` and `inlinecrypt` superblock
  flags for `/data`. The collector reads the target and block device number
  of `/dev/block/mapper/userdata` before and after the mount observation.
  This number must match `/data` and differ from `/metadata`.
- From `service list`, retain the registered `vold`,
  `android.hardware.security.keymint.IKeyMintDevice/default`,
  `android.hardware.boot.IBootControl/default` and
  `android.hardware.usb.gadget.IUsbGadget/default` names. Capture only the names.
  BootControl registration and the fitted UFS properties establish the
  presence of the Android slot-control interface and its boot metadata.
  Slot health and A/B updates require their own runtime checks.
- The Qualcomm gadget HAL uses configfs mode `2` and can leave
  `sys.usb.state` empty or stale. Its AIDL service must be present.
  Mode `1` requires the `adb` function in the state property. Both modes
  require the authenticated and unauthorized USB observations.

Save the normalized observations in a private directory. The report uses
neither full property dumps nor USB serials, user file contents, key material,
full mount tables or raw logs. Earlier logs can help diagnose refusal. Release
acceptance needs the current mounted userdata and registered services.

## Record format

Use schema version 5 for new physical records. The verifier also accepts
existing physical records with schema versions 2 through 4. The
`--fixture` path accepts schema version 1. Fields named `*_sha256` and
`vbmeta_digest` are lowercase 64-character hexadecimal strings.

| Object | Fields and values |
|---|---|
| Top level | `schema_version` 5, `evidence_class` `physical`, `boot`, `storage`, `runtime`, `adb`. |
| `boot` | `abi`, `architecture`, `release_id`, `slot_suffix`, `pid1`, `selinux`, `axion_version`, `device`, `product_device`, `board_compatible`, `soc_compatible`, integer `soc_id`, `profile_id`, `boot_sha256`, `avb_receipt_sha256`, `vbmeta_digest`, `verifiedbootstate`, `vbmeta_device_state`, `veritymode`, string `flash_locked`, `boot_device` `1d84000.ufshc`, `boot_devices` `soc/1d84000.ufshc` and `boot_control` `android.hardware.boot.IBootControl/default`. The profile ID is `axionos-2.9-20261123-uke`. Use the full boot image readback SHA-256 from the verified trial. |
| `storage` | `data` and `metadata` mount objects, strings `ro_crypto_metadata_enabled`, `ro_crypto_metadata_init_delete_all_keys`, `ro_crypto_state`, `ro_crypto_type` and the filtered `binder_services` array. The key deletion setting must read `false`. Mount objects contain `root`, `source`, `filesystem`, and the decimal major:minor string `device`. The `data` object also has the filtered `super_options` array, `mapper_target`, and `mapper_device`. |
| `runtime` | `boot_completed`, `checkpoint_committed`, `update_engine`, and `update_verifier` contain the observed property values or `null` when unavailable. |
| `adb` | Strings `ro_adb_secure`, `ro_debuggable`, `ro_secure`, `usb_state` or `null`, and the `approved_before`, `unknown`, and `approved_after` attempts. The `usb_gadget` object records `configfs` and `service`, which is `null` if the AIDL service was absent. |
| Authorized attempts | `transport` `usb`, `state` `device`, `usb_port_sha256`, `key_sha256`, `boot_id_sha256`, `challenge`, `response`, integer `shell_uid`. |
| Unknown attempt | `transport` `usb`, `state` `unauthorized`, `usb_port_sha256`, `key_sha256`, `shell_result` `device unauthorized`. |
