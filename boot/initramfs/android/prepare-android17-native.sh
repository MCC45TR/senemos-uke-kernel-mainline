#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Private PC product inputs. No images, signing, installation or device access.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 9 ]]; then
    echo "Usage: ${0##*/} KERNEL_TREE CORE_ROOT RAMDISK_JSON JSON_SHA256 ROM_TREE QTEE_OVERLAY GPU_DIR TOUCH_DIR NEW_OUTPUT" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
stock=$(realpath -e -- "$5")
tee=$(realpath -e -- "$6")
gpu=$(realpath -e -- "$7")
touch=$(realpath -e -- "$8")
out=$(realpath -e -- "$(dirname -- "$9")")/$(basename -- "$9")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d -- "$(dirname -- "$out")/.native.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum < "$1" | cut -d' ' -f1; }
check() { [[ -f $1 && ! -L $1 && $(digest "$1") == "$2" ]] || { echo "Wrong input: $1" >&2; exit 1; }; }
lock=$here/evolutionx-uke-20260821-qtee.json
check "$lock" 3bdef2234cfe91500880b97b2125649ddd5f798eb7c32878e761fa7c2ed5b5e1
# Copy only locked paths from the matching split policy and QTEE product.
jq -r '.policy.stock_files | to_entries[] | "\(.value)  \(.key)"' "$lock" > "$work/stock"
copy_inputs() {
    local list=$1 from=$2 to=$3 sum path
    while read -r sum path; do
        check "$from/$path" "$sum"
        install -Dm644 "$from/$path" "$to/$path"
        check "$to/$path" "$sum"
    done < "$list"
}
copy_inputs "$work/stock" "$stock" "$work/rom"
cp "$tee/SHA256SUMS" "$work/qtee"
check "$work/qtee" 624acee7a518e4251328f808832b5d82b4e85c7fd4d3c1fcab7bfc8dcf17ff7a
root=$work/result
bash "$here/prepare-android17-display.sh" "$1" "$2" "$3" "$4" "$root"
release=$(jq -er .release_id "$root/display.json")
config=$2/usr/lib/modules/$release/config
for option in CONFIG_FW_LOADER=y CONFIG_SECURITY_SELINUX=y 'CONFIG_EXTRA_FIRMWARE=""'; do
    grep -Fxq "$option" "$config"
done
copy_inputs "$work/qtee" "$tee" "$root"
chmod 0755 "$root/vendor/bin/qseecomd"
mv "$root/SHA256SUMS" "$root/display-inputs.sha256"
vendor=$root/vendor/etc/selinux
odm=$root/odm/etc/selinux
fw=$root/vendor/firmware
list=$here/uke-android17-display.sha256
# Reuse both approved panel variants. The driver selects the fitted one.
mkdir -p "$fw"
bash "$here/../stage-emergency-touch.sh" "$touch" "$fw"
check "$fw/odm-NOTICE.xml.gz" 71aef2c9cb076992714858bd3861590e7329c82098501c19a7075b00c9540727
while read -r sum path; do
    if [[ $path == qcom/gen71100_* ]]; then
        input=$gpu/${path#qcom/}
        check "$input" "$sum"
        install -m644 "$input" "$fw/$path"
    fi
    check "$fw/$path" "$sum"
    printf '/vendor/firmware/%s u:object_r:vendor_uke_display_fw:s0\n' "${path//./[.]}"
done < "$list" >> "$vendor/vendor_file_contexts"
[[ $(grep -c 'vendor_uke_display_fw:' "$vendor/vendor_file_contexts") == 5 ]]
while read -r sum path; do
    [[ $(matchpathcon -n -f "$vendor/vendor_file_contexts" "/vendor/firmware/$path") == u:object_r:vendor_uke_display_fw:s0 ]]
done < "$list"
cat "$here/uke-android17-display.cil" >> "$vendor/vendor_sepolicy.cil"
# Recompile once with both changes and keep the product mapping checksums.
(
    cd "$work/rom"
    secilc -m -M true -G -c 30 -o "$odm/precompiled_sepolicy" -f /dev/null \
        system/etc/selinux/{plat_sepolicy,mapping/202604}.cil \
        system_ext/etc/selinux/{system_ext_sepolicy,mapping/202604}.cil \
        product/etc/selinux/{product_sepolicy,mapping/202604}.cil \
        vendor/etc/selinux/plat_pub_versioned.cil "$vendor/vendor_sepolicy.cil" \
        odm/etc/selinux/odm_sepolicy.cil system/etc/selinux/plat_sepolicy_genfs_202604.cil
)
find "$root"/{vendor,odm} -type d -exec chmod 0755 {} +
chmod 0644 "$odm/precompiled_sepolicy"
jq -n --slurpfile screen "$root/display.json" --slurpfile tee "$root/qtee-provenance.json" \
    --arg policy "$(digest "$odm/precompiled_sepolicy")" --arg files "$(digest "$list")" \
    '{schema_version:1,scope:"private-native-inputs",display:$screen[0],qtee:$tee[0],
      precompiled_policy_sha256:$policy,display_firmware_manifest_sha256:$files}' > "$root/native.json"
(cd "$root"; find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
mv -nT -- "$root" "$out"
[[ ! -e $root ]]
