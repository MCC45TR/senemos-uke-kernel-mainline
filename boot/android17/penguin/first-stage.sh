#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC development composition only. Only VM runs can produce a manifest.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 8 ]] || {
    echo "Usage: $0 GEN_INIT_CPIO INSPECTOR DEV MODULE_TREE PRODUCT_OUT FSTAB VBMETA_SYSTEM NEW_OUTPUT" >&2
    echo "       $0 --payload-only GEN_INIT_CPIO INSPECTOR DEV MODULE_TREE PRODUCT_OUT FSTAB NEW_OUTPUT" >&2
    echo "       $0 --split-v4 GEN_INIT_CPIO INSPECTOR DEV MODULE_TREE PRODUCT_OUT FSTAB NEW_OUTPUT" >&2
    exit 2
}
kind=local-vm
if [[ $1 == --payload-only ]];then kind=local-payload;shift;fi
if [[ $1 == --split-v4 ]];then kind=split-v4;shift;fi
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
generator=$(realpath -e "$1")
inspector=$(realpath -e "$2")
dev=$(realpath -e "$3")
tree=$(realpath -e "$4")
product=$(realpath -e "$5")
fstab=$(realpath -e "$6")
if [[ $kind == local-vm ]];then vbmeta=$(realpath -e "$7");fi
out=$(realpath -e "$(dirname "${!#}")")/$(basename "${!#}")
[[ ! -e $out && ! -L $out && -x $generator && -x $inspector ]]
work=$(mktemp -d "${out}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" | cut -d' ' -f1; }
(cd "$dev";sha256sum --strict --quiet -c SHA256SUMS)
release=$(<"$dev/kernel.release")
[[ $release =~ ^7\.3\.[0-9]+-uke-local$ ]]
(cd "$tree";sha256sum --strict --quiet -c SHA256SUMS)
grep -Fxq "release=$release" "$tree/senemos.txt"
for name in Image config modules.tar.zst sm7675-xiaomi-uke.dtb;do
    grep -Fxq "$(digest "$dev/$name")  $name" "$tree/senemos.txt"
done
[[ -f $fstab ]]
child=
if [[ $kind == local-vm ]];then
    [[ -f $vbmeta && $(stat -c%s "$vbmeta") -le 8192 ]]
    child=$(digest "$vbmeta")
fi
[[ $(digest "$here/../lineage/storage.json") == 82828bfb9413bd97e366e14976870d674116ece3d7439688eccec9c57bde6256 ]]
cp "$fstab" fstab
[[ $(digest fstab) == "$(jq -er .first_stage_fstab_sha256 "$here/../lineage/storage.json")" ]]
cp "$product/ramdisk/init" init
grep -Fxq "$(digest init)  ramdisk/init" "$product/init.sha256"
file init | grep -q 'ARM aarch64.*statically linked.*Android 37'

# Generate from an explicit inventory. Neither additional files nor symlinks
# from the module tree should become part of the boot archive.
prefix=lib/modules/$release
mode=shared
if grep -Fxq 'boot_profile=penguin-standalone-v4' "$tree/senemos.txt";then mode=standalone;fi
bash "$here/early-modules.sh" "$mode" >early
count=$(wc -l <early)
grep -Fxq "$(digest early)  early" "$tree/senemos.txt"
cp -a "$tree/first_stage_ramdisk" ramdisk
[[ -z $(find ramdisk ! -type f ! -type d -print -quit) ]]
cmp early "ramdisk/$prefix/modules.load"
printf '%s\n' 'options qcom_ice use_wrapped_keys=1' | cmp - "ramdisk/$prefix/modules.options"
{
    cat early
    printf '%s\n' modules.{alias,blocklist,dep,load,options,preloaded,softdep}
} | sed "s|^|$prefix/|" | sort >expected
(cd ramdisk;find . -type f -printf '%P\n'|sort|cmp - ../expected)
(cd ramdisk; xargs -d '\n' sha256sum <../expected) >actual
sed -n 's|  \./first_stage_ramdisk/|  |p' "$tree/SHA256SUMS" | cmp - actual
grep -Fxq "$(digest "$tree/modules.verified")  modules.verified" "$tree/senemos.txt"
head -n "$count" "$tree/modules.verified" | sort -k2 | cmp - <(grep '  lib/modules/.*/kernel/' actual)
# Generate only the parent directories required by the approved files.
awk -F/ '{p=$1; print p; for (i=2;i<NF;i++) {p=p "/" $i; print p}}' expected | sort -u >directories
(cd ramdisk;find lib -type d -print | sort | cmp - ../directories)
{
    for dir in dev proc sys run tmp mnt metadata debug_ramdisk second_stage_resources first_stage_ramdisk;do
        echo "dir /$dir 0755 0 0"
    done
    echo 'file /init init 0750 0 0'
    echo 'file /first_stage_ramdisk/fstab.qcom fstab 0644 0 0'
    while read -r dir;do echo "dir /$dir 0755 0 0";done <directories
    while read -r path;do echo "file /$path ramdisk/$path 0644 0 0";done <expected
} >archive.list
"$generator" -t 0 archive.list >archive
bash "$repo/boot/initramfs/android/prepare-first-stage.sh" combined "$inspector" archive "$(digest archive)" result
files=(first-stage.cpio.gz android-ramdisk.json)
if [[ $kind == split-v4 ]];then
    grep -Fxq 'boot_profile=penguin-standalone-v4' "$tree/senemos.txt"
    grep -Fxq 'CONFIG_CMDLINE=""' "$dev/config"
    for option in RD_GZIP BOOT_CONFIG QCOM_UKE_ABL_DT BLK_DEV_INITRD;do
        grep -Fxq "CONFIG_$option=y" "$dev/config"
    done
    # ABL concatenates platform before generic. The latter only adds init.
    grep -v '^file /init ' archive.list >platform.list
    grep '^file /init ' archive.list >generic.list
    for part in platform generic;do
        "$generator" -t 0 "$part.list" |gzip -n -9 >"result/$part.cpio.gz"
        files+=("$part.cpio.gz")
    done
fi
if [[ $kind == local-vm ]];then
    payload=result/first-stage.cpio.gz
    printf 'uke-android-first-stage 1\n%s\n%s %s %s\n%s %s\n' "$release" \
        "$(stat -c%s "$payload")" "$(stat -c%s archive)" "$(digest "$payload")" \
        "$(stat -c%s "$vbmeta")" "$child" >result/manifest
    "$inspector" --verify-dualboot-android result/manifest "$payload" "$vbmeta"
    files+=(manifest)
fi
jq -e --arg release "$release" --arg init "$(digest init)" --arg fstab "$(digest fstab)" \
    --arg modules "$(digest actual)" --arg child "$child" --arg kind "$kind" \
    --arg image "$(digest "$dev/Image")" --arg config "$(digest "$dev/config")" \
    '. + {release_id:$release, evidence_class:$kind,init_sha256:$init,fstab_sha256:$fstab,
        kernel_image_sha256:$image,kernel_config_sha256:$config,module_ramdisk_sha256:$modules}
        + (if $kind=="local-vm" then {vbmeta_system_sha256:$child} else {} end)' result/android-ramdisk.json >receipt
mv receipt result/android-ramdisk.json
(cd result;chmod 0400 "${files[@]}";sha256sum "${files[@]}" >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
