#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Private source inputs only. Every writable filesystem is a fresh test file.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]] || { echo "Usage: $0 ROM_INPUT_DIRECTORY" >&2; exit 2; }
android=$(cd -- "$(dirname -- "$0")/../../boot/initramfs/android" && pwd)
tool=$android/android17-storage.sh
reference=$android/evolutionx-uke-20260821.json
inputs=$(realpath -e -- "$1")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum < "$1" | cut -d' ' -f1; }
pin=$(digest "$reference")
reject() {
    local why=$1
    shift
    if "$tool" "$@" denied > log 2>&1; then echo "Accepted $why" >&2; exit 1; fi
    [[ ! -e denied ]]
    grep -Fq "$why" log || { cat log >&2; exit 1; }
}
for dir in first repeat; do
    "$tool" prepare "$reference" "$pin" "$inputs" "$dir"
    (cd "$dir"; sha256sum --check --strict --quiet SHA256SUMS)
done
diff -qr first repeat
cmp first/first_stage_ramdisk/fstab.qcom first/vendor/etc/fstab.qcom
cmp "$inputs/vendor/etc/charger_fw_fstab.qti" first/vendor/etc/charger_fw_fstab.qti
! grep -q 'formattable' first/vendor/etc/fstab.qcom || exit 1
grep -Eq '/mnt/vendor/persist[[:space:]]+ext4[[:space:]]+ro,noload,' first/vendor/etc/fstab.qcom
cp -r --preserve=mode first/vendor vendor
mkdir -p odm/etc
# e2fsprogs populates from host uid/gid. Set only the disposable
# filesystem's file metadata to the corresponding Android product IDs.
image() {
    local part=$1
    truncate -s 0 "$part.img"
    truncate -s 16M "$part.img"
    mkfs.ext4 -q -F -d "$part" "$part.img"
    if [[ $part == vendor ]]; then
        for entry in /etc/{fstab.qcom,charger_fw_fstab.qti,init/hw/init.qcom.rc,init/hw/init.target.rc}; do
            printf 'sif %s uid 0\nsif %s gid 0\n' "$entry" "$entry"
        done > edit
        debugfs -w -f edit vendor.img >fs.log 2>&1
    fi
}
lock() {
    jq --arg v "$(digest vendor.img)" --arg o "$(digest odm.img)" \
        '.logical_partitions.vendor=$v | .logical_partitions.odm=$o' "$reference" > trial
}
image vendor
image odm
lock
"$tool" verify-images trial "$(digest trial)" . proof
jq -e --arg pin "$(digest trial)" --arg v "$(digest vendor.img)" --arg o "$(digest odm.img)" '
    .profile_sha256==$pin and .vendor_sha256==$v and .odm_sha256==$o
' proof/vendor-storage.json >/dev/null
reject 'Unexpected digest' verify-images "$reference" "$pin" .
cp "$inputs/vendor/etc/fstab.qcom" odm/etc/fstab.qcom
image odm
lock
reject 'Unexpected odm fstab selection' verify-images trial "$(digest trial)" .
mv odm/etc/fstab.qcom inactive
image odm
cp inactive vendor/etc/fstab.alt
image vendor
lock
reject 'Unexpected vendor fstab selection' verify-images trial "$(digest trial)" .
mv vendor/etc/fstab.alt inactive
for path in fstab.qcom init/hw/init.qcom.rc init/hw/init.target.rc charger_fw_fstab.qti; do
    if [[ $path == charger_fw_fstab.qti ]]; then
        echo '/dev/block/by-name/userdata /data f2fs defaults formattable' >> "vendor/etc/$path"
    else
        cp "$inputs/vendor/etc/$path" "vendor/etc/$path"
    fi
    image vendor
    lock
    reject "Unexpected digest for ${path##*/}" verify-images trial "$(digest trial)" .
    cp "first/vendor/etc/$path" "vendor/etc/$path"
done
# Even an updated test manifest must not authorize an init write to persist.
echo '    chmod 0777 /mnt/vendor/persist' >> vendor/etc/init/hw/init.target.rc
image vendor
lock
jq --arg h "$(digest vendor/etc/init/hw/init.target.rc)" '.second_stage.product["init.target.rc"]=$h' trial > altered
reject 'Unexpected vendor init storage commands' verify-images altered "$(digest altered)" .
echo 'PASS repeatable vendor sources, two raw ext4 images, selection, charger, init and fstab refusals'
