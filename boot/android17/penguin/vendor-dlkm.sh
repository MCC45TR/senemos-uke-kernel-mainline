#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline PC composition from check-senemos.sh output. No AVB keys or flashing.
set -Eeuo pipefail
export LC_ALL=C E2FSPROGS_FAKE_TIME=1672531200
umask 077
[[ $# == 4 ]] || { echo "Usage: $0 DEV MODULE_TREE PRODUCT_OUT NEW_OUTPUT" >&2;exit 2; }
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
# Keep the historical 7.3.8 list intact. Senemos with modular RC needs rc-core first.
sed -e '/^kernel\/drivers\/media\/cec\/core\/cec\.ko\.zst$/i kernel/drivers/media/rc/rc-core.ko' \
    -e 's/\.zst$//' "$repo/boot/initramfs/android/uke-android17-display.modules" >late
[[ $(wc -l <late) == 22 && $(wc -l <"$tree/modules.verified") == 57 ]]
grep -Fxq "$(digest late)  late" "$tree/senemos.txt"
prefix=lib/modules/uke-display
cp -a "$tree/vendor_dlkm" fs
[[ -d fs && ! -L fs && -z $(find fs ! -type f ! -type d -print -quit) ]]
cmp late "fs/$prefix/modules.load"
for control in alias blocklist options preloaded softdep;do
    [[ ! -s fs/$prefix/modules.$control ]]
done
awk 'NR==FNR {order[$1]=NR;next}
     {p=$1; if(!sub(/:$/,"",p) || !order[p] || seen[p]++) exit 1
      for(i=2;i<=NF;i++) if(!order[$i] || order[$i]>=order[p]) exit 1}
     END {if(FNR!=22) exit 1}' late "fs/$prefix/modules.dep"
{ cat late;printf '%s\n' modules.{alias,blocklist,dep,load,options,preloaded,softdep}; } |
    sed "s|^|$prefix/|" | sort >expected
awk -F/ '{p=$1;print p;for(i=2;i<NF;i++){p=p "/" $i;print p}}' expected | sort -u >dirs
(cd fs;find . -type f -printf '%P\n'|sort|cmp - ../expected
 find . -mindepth 1 -type d -printf '%P\n'|sort|cmp - ../dirs
 xargs -d '\n' sha256sum <../expected >../actual)
sed -n 's|  \./vendor_dlkm/|  |p' "$tree/SHA256SUMS" | cmp - actual
sed -n "36,57s|  lib/modules/$release/|  |p" "$tree/modules.verified" >verified
(cd "fs/$prefix";xargs -d '\n' sha256sum <"$work/late") | cmp - verified
# Also bind every module to the original kernel archive, independent of staged hashes.
sed "s|^|lib/modules/$release/|" late >selected
mkdir original
tar --zstd -xf "$dev/modules.tar.zst" -C original -T selected
(cd "original/lib/modules/$release";sha256sum --strict --quiet -c "$work/verified")
find fs -type d -exec chmod 755 {} +
find fs -type f -exec chmod 644 {} +
system=$(digest "$product/system.img")
grep -Fxq "$system  system.img" "$product/framework.sha256"
debugfs -R 'cat /system/etc/selinux/plat_file_contexts' "$product/system.img" >plat 2>debugfs.log
[[ -s plat ]]
make_uuid() {
    local h
    h=$(cat "$1" actual plat | sha256sum | cut -d' ' -f1)
    printf '%s-%s-5%s-9%s-%s' "${h:0:8}" "${h:8:4}" "${h:13:3}" "${h:17:3}" "${h:20:12}"
}
mkdir result
img=result/vendor_dlkm.img
truncate -s 16M "$img"
mkfs.ext4 -qF -L vendor_dlkm -b 4096 -U "$(make_uuid late)" -O ^has_journal \
    -E lazy_itable_init=0,hash_seed="$(make_uuid verified)" "$img"
e2fsdroid -e -a /vendor_dlkm -T "$E2FSPROGS_FAKE_TIME" -S plat -f fs "$img"
e2fsck -fn "$img" >check.log
printf 'u:object_r:vendor_file:s0\0' >context
while read -r path;do
    debugfs -R "cat /$path" "$img" 2>>debugfs.log | cmp - "fs/$path"
    debugfs -R "ea_get -f observed /$path security.selinux" "$img" 2>>debugfs.log
    cmp context observed
    unlink observed
done <expected
cp late result/modules.load
{
    echo 'evidence_class=local-payload'
    cat "$tree/senemos.txt"
    echo "$system  system.img"
    sha256sum plat actual
} >result/vendor-dlkm.txt
(cd result;chmod 0400 vendor_dlkm.img modules.load vendor-dlkm.txt
 sha256sum vendor_dlkm.img modules.load vendor-dlkm.txt >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
