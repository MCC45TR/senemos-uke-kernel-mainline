#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the complete AxionOS first-trial image set on the host.
set -Eeuo pipefail
export LC_ALL=C
umask 077

evidence_class=source-built
if [[ ${1:-} == --diagnostic ]]; then
    evidence_class=diagnostic
    shift
fi
if (( $# != 5 )); then
    printf 'Usage: %s [--diagnostic] VERIFIED_BOOT_DIR AVB_DIR AVB_RECEIPT_SHA256 IMAGE_DIR TRUSTED_PUBLIC_KEY_PEM\n' "${0##*/}" >&2
    exit 64
fi
reject() { printf 'AxionOS P3 image cohort refused. %s\n' "$1" >&2; exit 1; }
digest() { sha256sum < "$1" | cut -d ' ' -f 1; }
identity() { stat -Lc '%d:%i:%s:%y:%z' -- "$1"; }

boot_dir=$(realpath -e -- "$1")
avb_dir=$(realpath -e -- "$2")
receipt_pin=$3
image_dir=$(realpath -e -- "$4")
public_key=$(realpath -e -- "$5")
here=$(cd -- "$(dirname -- "$0")" && pwd)
lock=$here/../initramfs/android/axion-uke-20261123.json
manifest=$boot_dir/unified-boot-manifest.json
receipt=$avb_dir/avb-receipt.json
for record in "$manifest" "$receipt" "$public_key"; do
    [[ -f $record && $(stat -c %s -- "$record") -le 65536 ]] || reject 'Invalid manifest, receipt or public key.'
done
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cp -- "$manifest" "$receipt" "$work/"
manifest=$work/unified-boot-manifest.json
receipt=$work/avb-receipt.json
[[ $receipt_pin =~ ^[a-f0-9]{64}$ && $(digest "$receipt") == "$receipt_pin" ]] ||
    reject 'The AVB receipt does not match its independent pin.'

openssl pkey -pubin -in "$public_key" -pubout -out "$work/trusted.pem"
avbtool extract_public_key --key "$work/trusted.pem" --output "$work/trusted.avbpubkey"
cmp -s -- "$work/trusted.avbpubkey" "$avb_dir/signing-key.avbpubkey" ||
    reject 'The image set does not use the supplied AVB signing key.'

if ! jq -enr --slurpfile locks "$lock" --slurpfile manifests "$manifest" --slurpfile receipts "$receipt" \
    --arg class "$evidence_class" '
    def hash: type == "string" and test("^[a-f0-9]{64}$");
    [$locks, $manifests, $receipts] | select(all(.[]; length == 1)) |
    $locks[0] as $lock | $manifests[0] as $boot | $receipts[0] as $avb |
    $avb.system_companion as $system |
    ($lock.files | {"init_boot.img", "vendor_boot.img", "dtbo.img"}) as $aux |
    $avb.logical_images as $images |
    select($boot.schema_version == 1 and $boot.architecture == "aarch64" and
        $boot.boot.boot_sha256 == $avb.boot_sha256 and
        $boot.module_inventory_sha256 == $avb.module_inventory_sha256 and
        $boot.android_bootstrap.ota_sha256 == $lock.ota_sha256 and
        $boot.android_bootstrap.profile_id == $lock.profile_id and
        $avb.schema_version == 1 and $avb.profile_id == $lock.profile_id and
        $avb.ota_sha256 == $lock.ota_sha256 and $avb.vbmeta_flags == 0 and $avb.proof_only == true and
        $avb.rollback_index == 0 and $avb.rollback_index_location == 0 and
        $avb.reference_vbmeta_sha256 == $lock.files["vbmeta.img"] and $avb.fixed_auxiliary == $aux and
        $system.release_id == $boot.release_id and $system.boot_sha256 == $avb.boot_sha256 and
        $system.reference_vbmeta_system_sha256 == $lock.files["vbmeta_system.img"] and
        $system.rollback_index == 1 and $system.rollback_index_location == 1 and
        $system.system_sha256 == $images["system.img"] and
        all($system.init_sha256, $images["system.img"], $images["vendor.img"], $images["odm.img"]; hash) and
        ($images | keys - ["system.img", "vendor.img", "odm.img", "system_ext.img", "product.img", "vendor_dlkm.img"] == [])) |
    select(if $class == "source-built" then
        $avb.p3_ota_isolation != null and $boot.android_bootstrap.fstab_sha256 == $lock.system_chain_fstab_sha256 and
        $boot.android_bootstrap.donor_fstab_sha256 == $lock.files["fstab.qcom"] and
        ($avb.metadata_key_init | .delete_all_keys == false and (.vendor_build_prop_sha256 | hash)) and
        ($system.init_rpm | .schema_version == 1 and .init_sha256 == $system.init_sha256 and
            .signing_key_fingerprint == "2204a661ea630a5303500085538797e72a3e4eca" and
            (.nevra | test("^uke-axion-init-[0-9]+[.][0-9]+[.][0-9]+-1[.]fc[0-9]+[.]aarch64$")) and
            all(.rpm_sha256, .platform_manifest_sha256; hash))
        else true end) |
    select(if $avb.lab_adb_product == null then $images["product.img"] == null
        else ($avb.lab_adb_product | .activation == "keys-only" and
            .usb_enabled_by_companion == false and .product_sha256 == $images["product.img"] and
            (.product_sha256 | hash)) end) |
    select(if $avb.p3_ota_isolation == null then $images["system_ext.img"] == null
        else ($avb.p3_ota_isolation | .activation == "remove-stock-updater" and
            .removed_updater.apk_sha256 == $lock.p3_ota_isolation_reference.updater_sha256 and
            .system_ext_sha256 == $images["system_ext.img"] and (.system_ext_sha256 | hash)) end) |
    select(if $avb.late_modules == null then $images["vendor_dlkm.img"] == null
        else ($images["vendor_dlkm.img"] | hash) end) |
    select(if $avb.recovery_companion == null then true
        else ($avb.recovery_companion | .role == "recovery" and .root_descriptor_verified == true and
            .avb_mode == "direct-hash-leaf" and .kernel_release == $boot.release_id and
            .kernel_source_commit == $boot.proof_source_commit and
            (.recovery_sha256 | hash)) end) |
    ($aux + $lock.p3_stock_avb_images + {
        "boot.img": $avb.boot_sha256,
        "vbmeta_system.img": $system.vbmeta_system_sha256,
        "product.img": $lock.lab_adb_product_reference.product_sha256,
        "system_ext.img": $lock.p3_ota_isolation_reference.system_ext_sha256
    } + $images +
        (if $avb.recovery_companion == null then {} else {"recovery.img": $avb.recovery_companion.recovery_sha256} end)) |
    select(all(.[]; hash)) | to_entries[] | [.key, .value] | @tsv
' > "$work/expected.tsv"; then
    reject 'The boot manifest and exact image provenance do not describe a matching first-trial cohort.'
fi
[[ -f $avb_dir/vbmeta.img && $(stat -Lc %s -- "$avb_dir/vbmeta.img") == 8192 ]] ||
    reject 'The expected AVB root container is missing.'
printf 'vbmeta.img\t%s\n' "$(digest "$avb_dir/vbmeta.img")" >> "$work/expected.tsv"

while IFS=$'\t' read -r name expected; do
    candidate=$(realpath -e -- "$image_dir/$name")
    [[ -f $candidate ]] || reject "Missing regular image $name."
    printf '%s\t%s\n' "$name" "$(identity "$candidate")" >> "$work/before.tsv"
    [[ $(digest "$candidate") == "$expected" ]] || reject "The bytes for $name do not match."
    ln -s -- "$candidate" "$work/$name"
done < "$work/expected.tsv"

if jq -e 'has("metadata_key_init")' "$receipt" >/dev/null; then
    vendor_props_hash=$(jq -er '
        .metadata_key_init | select(.delete_all_keys == false) |
        .vendor_build_prop_sha256 | select(test("^[0-9a-f]{64}$"))
    ' "$receipt") || reject 'Invalid KeyMint preservation receipt.'
    debugfs -R 'cat /build.prop' "$work/vendor.img" > "$work/vendor-build.prop"
    [[ $(digest "$work/vendor-build.prop") == "$vendor_props_hash" ]] ||
        reject 'The signed vendor property bytes do not match the KeyMint preservation receipt.'
fi

descriptor_roles() {
    avbtool info_image --image "$work/$1.img" |
        awk -v rollback="$2" '
             /^Rollback Index:/ { if ($3 != rollback) exit 1; indices++ }
             /^Rollback Index Location:/ { if ($4 != 0) exit 1; locations++ }
             /^Flags:/ { if ($2 != 0) exit 1; flags++ }
             /^ +Partition Name: +[a-z_]+$/ { print $3 }
             END { if (indices != 1 || locations != 1 || flags != 1) exit 1 }' | sort
}
descriptor_roles vbmeta 0 | cmp -s - <(printf '%s\n' boot dtbo init_boot odm recovery system_dlkm vbmeta_system vendor vendor_boot vendor_dlkm) ||
    reject 'Unexpected partitions in the AVB root metadata.'
descriptor_roles vbmeta_system 1 | cmp -s - <(printf '%s\n' product system system_ext) ||
    reject 'Unexpected partitions in the AVB system metadata.'
avbtool verify_image --image "$work/vbmeta.img" --key "$work/trusted.pem" \
    --expected_chain_partition "vbmeta_system:1:$work/trusted.avbpubkey" --follow_chain_partitions > "$work/avb-check.log" ||
    reject 'Verification of the signed AVB root or child image failed.'
while IFS=$'\t' read -r name _; do
    printf '%s\t%s\n' "$name" "$(identity "$work/$name")"
done < "$work/expected.tsv" | cmp -s - "$work/before.tsv" || reject 'An input changed during verification.'

vbmeta_digest=$(avbtool calculate_vbmeta_digest --hash_algorithm sha256 --image "$work/vbmeta.img")
[[ $vbmeta_digest =~ ^[a-f0-9]{64}$ ]] || reject 'The verified vbmeta digest is unavailable.'
jq -n --arg evidence_class "$evidence_class" --arg receipt_sha256 "$receipt_pin" \
    --arg vbmeta_digest "$vbmeta_digest" --rawfile hashes "$work/expected.tsv" '
    {schema_version:1, $evidence_class, $receipt_sha256, $vbmeta_digest,
     images:($hashes | split("\n") | map(select(length > 0) | split("\t") | {key:.[0], value:.[1]}) | from_entries)}
'
