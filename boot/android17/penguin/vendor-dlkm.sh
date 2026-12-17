#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline PC composition from check-senemos.sh output. No AVB keys or flashing.
set -Eeuo pipefail
export LC_ALL=C E2FSPROGS_FAKE_TIME=1672531200
umask 077
partition=vendor_dlkm
prefix=lib/modules/uke-display
kind=vendor_file
range=39,60p
count=22
group=late
if [[ ${1:-} == --system ]];then
    partition=system_dlkm
    prefix=lib/modules
    kind=system_dlkm_file
    range=36,38p
    count=3
    group=system
    shift
fi
[[ $# == 4 ]] || { echo "Usage: $0 [--system] DEV MODULE_TREE PRODUCT_OUT NEW_OUTPUT" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../../.." && pwd)
dev=$(realpath -e "$1")
tree=$(realpath -e "$2")
product=$(realpath -e "$3")
out=$(realpath -e "$(dirname "$4")")/$(basename "$4")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "${out}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" | cut -d' ' -f1; }
(cd "$dev";sha256sum --strict --quiet -c SHA256SUMS)
(cd "$tree";sha256sum --strict --quiet -c SHA256SUMS)
release=$(<"$dev/kernel.release")
[[ $release =~ ^7\.3\.[0-9]+-uke-local$ ]]
grep -Fxq "release=$release" "$tree/senemos.txt"
for name in Image config modules.tar.zst sm7675-xiaomi-uke.dtb;do
    grep -Fxq "$(digest "$dev/$name")  $name" "$tree/senemos.txt"
done
grep -Fxq "$(digest "$tree/modules.verified")  modules.verified" "$tree/senemos.txt"
if [[ $partition == system_dlkm ]];then
    cp "$repo/boot/android17/penguin/system.modules" inventory
else
    # Senemos with modular RC needs rc-core before CEC.
    sed -e '/^kernel\/drivers\/media\/cec\/core\/cec\.ko\.zst$/i kernel/drivers/media/rc/rc-core.ko' \
        -e 's/\.zst$//' "$repo/boot/initramfs/android/uke-android17-display.modules" >inventory
fi
[[ $(wc -l <inventory) == "$count" && $(wc -l <"$tree/modules.verified") == 60 ]]
grep -Fxq "$(digest inventory)  $group" "$tree/senemos.txt"
cp -a "$tree/$partition" fs
[[ -d fs && ! -L fs && -z $(find fs ! -type f ! -type d -print -quit) ]]
cmp inventory "fs/$prefix/modules.load"
for control in alias blocklist options preloaded softdep;do
    [[ ! -s fs/$prefix/modules.$control ]]
done
awk -v count="$count" 'NR==FNR {order[$1]=NR;next}
     {p=$1; if(!sub(/:$/,"",p) || !order[p] || seen[p]++) exit 1
      for(i=2;i<=NF;i++) if(!order[$i] || order[$i]>=order[p]) exit 1}
     END {if(FNR!=count) exit 1}' inventory "fs/$prefix/modules.dep"
{ cat inventory;printf '%s\n' modules.{alias,blocklist,dep,load,options,preloaded,softdep}; } |
    sed "s|^|$prefix/|" | sort >expected
awk -F/ '{p=$1;print p;for(i=2;i<NF;i++){p=p "/" $i;print p}}' expected | sort -u >dirs
(cd fs;find . -type f -printf '%P\n'|sort|cmp - ../expected
 find . -mindepth 1 -type d -printf '%P\n'|sort|cmp - ../dirs
 xargs -d '\n' sha256sum <../expected >../actual)
sed -n "s|  \\./$partition/|  |p" "$tree/SHA256SUMS" | cmp - actual
sed -n "$range" "$tree/modules.verified" | sed "s|  lib/modules/$release/|  |" >verified
(cd "fs/$prefix";xargs -d '\n' sha256sum <"$work/inventory") | cmp - verified
# Also bind every module to the original kernel archive, independent of staged hashes.
sed "s|^|lib/modules/$release/|" inventory >selected
mkdir original
tar --zstd -xf "$dev/modules.tar.zst" -C original -T selected
(cd "original/lib/modules/$release";sha256sum --strict --quiet -c "$work/verified")
find fs -type d -exec chmod 755 {} +
find fs -type f -exec chmod 644 {} +
system=$(digest "$product/system.img")
grep -Fxq "$system  system.img" "$product/framework.sha256"
if [[ $partition == system_dlkm ]];then
    debugfs -R 'stat /system/lib/modules' "$product/system.img" >symlink 2>debugfs.log
    grep -Fxq 'Fast link dest: "/system_dlkm/lib/modules"' symlink
fi
debugfs -R 'cat /system/etc/selinux/plat_file_contexts' "$product/system.img" >plat 2>debugfs.log
[[ -s plat ]]
make_uuid() {
    local h
    h=$(cat "$1" actual plat | sha256sum | cut -d' ' -f1)
    printf '%s-%s-5%s-9%s-%s' "${h:0:8}" "${h:8:4}" "${h:13:3}" "${h:17:3}" "${h:20:12}"
}
mkdir result
img=result/$partition.img
receipt=${partition/_/-}.txt
truncate -s 16M "$img"
mkfs.ext4 -qF -L "$partition" -b 4096 -U "$(make_uuid inventory)" -O ^has_journal \
    -E lazy_itable_init=0,hash_seed="$(make_uuid verified)" "$img"
e2fsdroid -e -a "/$partition" -T "$E2FSPROGS_FAKE_TIME" -S plat -f fs "$img"
e2fsck -fn "$img" >check.log
printf 'u:object_r:%s:s0\0' "$kind" >context
while read -r path;do
    debugfs -R "cat /$path" "$img" 2>>debugfs.log | cmp - "fs/$path"
    debugfs -R "ea_get -f observed /$path security.selinux" "$img" 2>>debugfs.log
    cmp context observed
    unlink observed
done <expected
cp inventory result/modules.load
{
    echo 'evidence_class=local-payload'
    cat "$tree/senemos.txt"
    echo "$system  system.img"
    sha256sum plat actual
} >"result/$receipt"
(cd result;chmod 0400 "$partition.img" modules.load "$receipt"
 sha256sum "$partition.img" modules.load "$receipt" >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
