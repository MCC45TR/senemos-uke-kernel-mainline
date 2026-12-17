#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect private development outputs without mounting partitions. The
# original product rules are pinned. Observed image hashes are not trust roots.
set -Eeuo pipefail
export LC_ALL=C
umask 077
qtee=0
if [[ ${1:-} == --qtee ]];then qtee=1;shift;fi
[[ $# == 1 ]] || { echo "Usage: $0 [--qtee] PRODUCT_OUT" >&2;exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$here/../lineage/storage.json
pin=82828bfb9413bd97e366e14976870d674116ece3d7439688eccec9c57bde6256
cd -- "$1"
work=$(mktemp -d "$PWD/.storage-check.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum <"$1" | cut -d' ' -f1; }
cp "$profile" "$work/input.json"
[[ $(digest "$work/input.json") == "$pin" ]]
declare -A raw=() files=()
for part in vendor odm;do
    file=$part.img
    [[ -f $file && ! -L $file && -s $file && $(stat -c%s "$file") -le 4294967296 ]]
    files[$part]=$(digest "$file")
    if [[ $(od -An -N4 -tx1 "$file"|tr -d ' ') == 3aff26ed ]];then
        # Bound both conversion size and scratch use on the output filesystem.
        block=$(od -An -j12 -N4 --endian=little -tu4 "$file")
        count=$(od -An -j16 -N4 --endian=little -tu4 "$file")
        (( block == 4096 && count > 0 && count <= 1048576 ))
        (( $(df -B1 --output=avail .|tail -1) > block*count+1073741824 ))
        (ulimit -f 4194304; simg2img "$file" "$work/$file")
        (( $(stat -c%s "$work/$file") == block*count ))
    else
        # Keep raw images on the same filesystem without copying gigabytes.
        ln -- "$file" "$work/$file"
    fi
    raw[$part]=$(digest "$work/$file")
done
# Check the installed script in the filesystem as well as the staging tree.
loader=/bin/vendor_modprobe.sh
debugfs -R "stat $loader" "$work/vendor.img" >"$work/loader.stat" 2>"$work/loader.log"
grep -Eq '^Inode: +[0-9]+ +Type: regular +Mode: +0755 ' "$work/loader.stat"
grep -Eq '^User: +0 +Group: +2000 ' "$work/loader.stat"
debugfs -R "ea_get -f $work/label $loader security.selinux" "$work/vendor.img" 2>>"$work/loader.log"
printf 'u:object_r:vendor_modinstall-sh_exec:s0\0' | cmp - "$work/label"
debugfs -R "cat $loader" "$work/vendor.img" 2>>"$work/loader.log" | cmp - "$here/vendor_modprobe.sh"
bash "$here/display-firmware.sh" image "$work/vendor.img"
composer=apex/com.android.hardware.graphics.composer.drm_hwcomposer.apex
debugfs -R "cat /$composer" "$work/vendor.img" 2>>"$work/loader.log" | cmp - "vendor/$composer"
jq --arg kernel "$(bash "$here/display-firmware.sh" init-hash)" \
    --arg vendor "${raw[vendor]}" --arg odm "${raw[odm]}" \
    '.second_stage.product["vendor/etc/init/hw/init.qti.kernel.rc"]=$kernel |
      .logical_partitions={vendor:$vendor,odm:$odm}' "$work/input.json" >"$work/profile.json"
bash "$here/../../initramfs/android/android17-storage.sh" verify-images \
    "$work/profile.json" "$(digest "$work/profile.json")" "$work" "$work/checked"
if (( qtee ));then
    bash "$here/qtee.sh" images . "$work" >"$work/qtee.json"
else
    echo null >"$work/qtee.json"
fi
for part in vendor odm; do [[ $(digest "$part.img") == "${files[$part]}" ]];done
jq --arg source "$pin" --arg vendor "${files[vendor]}" --arg odm "${files[odm]}" \
    --slurpfile transport "$work/qtee.json" \
    '. + {scope:"penguinos-development-storage", source_profile_sha256:$source, qtee_files:$transport[0],
          build_files_sha256:{"vendor.img":$vendor,"odm.img":$odm}}' "$work/checked/vendor-storage.json"
