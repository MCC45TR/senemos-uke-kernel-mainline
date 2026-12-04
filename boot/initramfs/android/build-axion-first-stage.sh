#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 9 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO INSPECTOR LINUX_TREE MODULE_ROOT MODULE_INVENTORY DER_CERT RELEASE AXION_INPUT_DIR NEW_OUTPUT" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
generator=$(realpath -e -- "$1")
inspector=$(realpath -e -- "$2")
tree=$(realpath -e -- "$3")
modules=$(realpath -e -- "$4")
inventory=$(realpath -e -- "$5")
certificate=$(realpath -e -- "$6")
release=$7
inputs=$(realpath -e -- "$8")
output=$(realpath -m -- "$9")
[[ -d $inputs && ! -e $output && ! -L $output ]]

lock=$here/axion-uke-20261123.json
profile=$(jq -er '.profile_id' "$lock")
init_hash=$(jq -er '.files["init_boot.img"]' "$lock")
donor_fstab_hash=$(jq -er '.files["fstab.qcom"]' "$lock")
for input in init_boot.img fstab.qcom; do
    [[ -f $inputs/$input && ! -L $inputs/$input ]]
done

work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp -- "$inputs/fstab.qcom" "$work/donor-fstab"
printf '%s  %s\n' "$donor_fstab_hash" "$work/donor-fstab" | sha256sum --check --strict --quiet
# Normal boots must take the hashtree from the signed vbmeta_system chain.
# Android switches DSU entries to its own /avb keys when it selects a GSI.
if ! awk '
    $1 == "system" && $2 == "/system" {
        if (NF != 5 || $3 !~ /^(erofs|ext4)$/ || seen[$3]++ ||
            $5 !~ /(^|,)avb=vbmeta_system(,|$)/ || !sub(/,avb_keys=[^,[:space:]]+$/, "")) exit 1
    }
    { print }
    END { if (seen["erofs"] != 1 || seen["ext4"] != 1) exit 1 }
' "$work/donor-fstab" > "$work/fstab"; then
    printf 'Unexpected AxionOS /system AVB configuration in the pinned fstab\n' >&2
    exit 1
fi
fstab_hash=$(sha256sum < "$work/fstab")
bash "$here/prepare-first-stage.sh" generic-init-boot "$inspector" "$inputs/init_boot.img" \
    "$init_hash" "$work/generic"
generic=$(jq -er .payload_sha256 "$work/generic/android-ramdisk.json")
inventory_hash=$(sha256sum < "$inventory")
certificate_hash=$(sha256sum < "$certificate")
jq -n --arg release_id "$release" --arg module_inventory_sha256 "${inventory_hash%% *}" \
    --arg module_certificate_sha256 "${certificate_hash%% *}" '
        {schema_version:1, architecture:"aarch64", $release_id, $module_inventory_sha256, $module_certificate_sha256}
    ' > "$work/storage.json"
printf 'kernel/drivers/md/%s.ko.zst\n' dm-mod dm-bufio dm-verity dm-snapshot dm-default-key > "$work/early-modules"
cat >> "$work/early-modules" <<'EOF'
kernel/drivers/phy/qualcomm/phy-qcom-qmp-ufs.ko.zst
kernel/drivers/soc/qcom/qcom_ice.ko.zst
kernel/drivers/ufs/host/ufs-qcom.ko.zst
kernel/drivers/tee/qcomtee/qcomtee.ko.zst
EOF
jq -er '.firmware_filesystem_modules[], .usb.early_modules[], .memory_modules[]' "$lock" >> "$work/early-modules"
bash "$here/prepare-first-stage-modules.sh" "$tree" "$tree/native-profile/tests/kernel-module-signatures-contract.sh" \
    "$modules" "$inventory" "$certificate" "$work/storage.json" "$work/early-modules" "$work/modules"
bash "$here/assemble-first-stage.sh" "$generator" "$inspector" "$work/generic/first-stage.cpio.gz" \
    "$generic" "$work/fstab" "${fstab_hash%% *}" "$work/modules" "$release" "$work/result"
jq --arg profile_id "$profile" --arg donor_fstab_sha256 "$donor_fstab_hash" --slurpfile lock "$lock" '
    . + {$profile_id, $donor_fstab_sha256, ota_sha256:$lock[0].ota_sha256, storage_admission:"uke-separate-fedora-v1",
         persist_block_readonly:true,
         snapshot_backend:$lock[0].snapshot_backend, metadata_encryption:$lock[0].metadata_encryption,
         tee_driver:$lock[0].tee_driver, usb_udc:$lock[0].usb.udc,
         firmware_filesystem_modules:$lock[0].firmware_filesystem_modules,
         memory_modules:$lock[0].memory_modules}
' "$work/result/android-ramdisk.json" > "$work/receipt.json"
mv -T -- "$work/receipt.json" "$work/result/android-ramdisk.json"
mv -T --no-clobber -- "$work/result" "$output"
test ! -e "$work/result"
