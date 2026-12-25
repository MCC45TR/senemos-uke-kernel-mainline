# Uke boot tree comparison

Use this on a private development PC with a prepared Senemos source tree, its exact config, the verified Cliffs7P base DTB and the matching Xiaomi Uke overlay. The POCO Pad X1 must already be booted and stable. Recheck the signed package, model, slot and approval independently.

1. Stream pc-abl-capture.sh through an authenticated root shell on the tablet. Save stdout privately on the PC with mode 0600. Stop if the script fails. The capture includes boot correlation data, display placement and firmware paths. Keep both files out of source trees and published artifacts.
2. Verify both OEM blob hashes against the retained extraction receipts. Run the PC entry point with the independently expected kernel release.

```sh
umask 077
./senemos-derle.sh --test-abl "$TREE" "$CONFIG" "$BASE_DTB" "$BOARD_DTBO" \
    "$CAPTURE" "$EXPECTED_RELEASE" >"$PRIVATE_REPORT"
```

For a comparison against the earlier 7.3.8-38-unstable installation, append `--baseline-38`. This mode checks the original tablet-mode input, unbound sleep client and unbound OCP provider and unbound Cliffs vibrator template, and runs the comparator regression suite. Use the default mode after installing a matching candidate. The default requires both Hall startup GPIOs, the ADSP sleep client and the OCP history driver. On the POCO Pad X1, the inherited PMIC vibrator node must be disabled with no platform device.

The PC replays the actual ABL transformation and bootconfig identity code with libfdt. It reconstructs the merged tree from the selected base, board metadata, overlay and display handoff. Other boot arguments, live RAM and per-unit values are outside this projection. Firmware-only Gunyah nodes and the SCM version string are reported separately.

Each row compares a node path, ordered compatible list and status with the live tree. The bus column shows drivers for devices that reference this node. A dash means no observed binding. A matching row may still have no driver. The required driver contract separately checks named path, bus and driver triples. The report cannot establish physical function, source provenance of the running binary or bootability.

Each candidate replay removes the required bus and driver bindings one
at a time from a private copy of the capture. Every removal must cause
the comparator to reject that binding. This covers the GPU clock controller,
MXC provider, PMK8550 PON and both SDAM banks independently of Adreno
and the power key. The baseline also exercises the SKU transformations.

## Firmware input sets

Each entry in `pc-abl-pairs.tsv` pins the release, Cliffs7P
`vendor_boot-2.dtb` SHA-256 and Uke `dtbo-0.dtb` SHA-256. Both bytestrings
must match the same entry. For a new release verify the archive identity,
both partition digests and the two extraction receipts before adding it.
A shared overlay digest can occur in multiple releases.

On the PC prepare one directory per input pair, in manifest order for
the input regression test. Each directory must contain the two named DTBs.

```sh
bash tools/build/test-pc-abl-pairs.sh "${rom_dirs[@]}"
./senemos-derle.sh --test-abl-set "$TREE" "$CONFIG" "$CAPTURE" \
    "$CAPTURE_RELEASE" "${rom_dirs[@]}" >"$PRIVATE_REPORT"
```

The set command snapshots the two files, configuration and live capture,
requires coverage of the entire manifest, and emits a single tab-separated
report only after all comparisons pass. Each firmware group uses the same
capture. The release argument identifies the running kernel in the capture.
When checking a later source tree or configuration, label the report as a
projection against the older boot. A separate capture on the candidate
remains necessary for a device result.
