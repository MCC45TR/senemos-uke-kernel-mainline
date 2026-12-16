#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare the signed display subset for a ROM producer. No image or slot writes.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 5 ]]; then
    echo "Usage: ${0##*/} KERNEL_TREE CORE_ROOT ANDROID_RAMDISK_JSON RECEIPT_SHA256 NEW_OUTPUT" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
tree=$(realpath -e -- "$1")
core=$(realpath -e -- "$2")
pin=$4
out=$(realpath -e -- "$(dirname -- "$5")")/$(basename -- "$5")
[[ ! -e $out && ! -L $out && $pin =~ ^[0-9a-f]{64}$ ]]
[[ -f $3 && ! -L $3 && $(stat -c%s "$3") -le 65536 ]]
work=$(mktemp -d -- "$(dirname -- "$out")/.display.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp -- "$3" "$work/receipt"
digest() { sha256sum < "$1" | cut -d' ' -f1; }
[[ $(digest "$work/receipt") == "$pin" ]]
jq -es '
    select(length==1) | .[0] |
    select(.schema_version==1 and .device=="uke" and .architecture=="aarch64" and
        .android_api==37 and (.release_id|test("^7[.]3[.][0-9]+-[1-9][0-9]*-unstable$")) and
        (.evidence_class=="inspection" or
            (.evidence_class=="prelink" and .avb_root_flags==0 and .avb_system_flags==0))) |
    .android_bootstrap={release_id,first_stage_module_names}
' "$work/receipt" > "$work/boot"
release=$(jq -er .release_id "$work/boot")
sed -E 's|^.*/||;s/\.ko\.zst$//;s/-/_/g' "$here/uke-android17.modules" > "$work/expected"
jq -er '.first_stage_module_names[]' "$work/boot" | cmp - "$work/expected"
selection=$here/uke-android17-display.modules
bash "$here/prepare-late-stage-modules.sh" "$tree" \
    "$tree/native-profile/tests/kernel-module-signatures-contract.sh" \
    "$core/usr/lib/modules/$release" \
    "$core/usr/lib/senemos/kernel-updates/$release/modules.sha256" \
    "$core/usr/share/senemos/uke/$release/module-signing.x509" \
    "$work/boot" "$selection" "$work/stage"
root=$work/result
target=$root/vendor_dlkm/lib/modules/uke-display
mkdir -p "$root/vendor_dlkm/lib/modules"
install -Dm644 "$here/uke-android17-display.rc" "$root/vendor/etc/init/uke-android17-display.rc"
mv "$work/stage/ramdisk/lib/modules/$release" "$target"
[[ ! -s $target/modules.preloaded ]]
sed 's/\.zst$//' "$selection" | cmp - "$target/modules.load"
cp "$work/stage/modules.sha256" "$root/display-modules.sha256"
(cd "$target"; sha256sum -c --strict --quiet "$root/display-modules.sha256")
# Dependency rows may be in any order. All dependencies must be selected
# and precede the consumer in the ROM load list.
awk '
    NR==FNR { if ($0 in pos) exit 1; pos[$0]=NR; next }
    {
        if (!sub(/:$/, "", $1) || !($1 in pos) || seen[$1]++) exit 1
        for (i=2; i<=NF; ++i) if (!($i in pos) || pos[$i]>=pos[$1]) exit 1
    }
    END { if (length(pos)!=21 || length(seen)!=length(pos)) exit 1 }
' "$target/modules.load" "$target/modules.dep"
find "$root/vendor_dlkm" -type d -exec chmod 0755 {} +
find "$root/vendor_dlkm" -type f -exec chmod 0644 {} +
jq -e --arg receipt "$pin" --arg load "$(digest "$target/modules.load")" \
    --arg modules "$(digest "$root/display-modules.sha256")" '
    {schema_version:1,scope:"android17-display-inputs",release_id,device,android_api,
     module_certificate_sha256,module_inventory_sha256,source_evidence:.evidence_class,
     first_stage_receipt_sha256:$receipt,modules_load_sha256:$load,modules_sha256:$modules,
     module_count:21}
' "$work/boot" > "$root/display.json"
(cd "$root"; find display.json display-modules.sha256 vendor vendor_dlkm -type f -print0 |
    sort -z | xargs -0 sha256sum > SHA256SUMS)
mv -nT -- "$root" "$out"
[[ ! -e $root ]]
