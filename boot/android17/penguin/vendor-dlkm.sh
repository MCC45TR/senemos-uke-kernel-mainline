#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline PC composition from check-senemos.sh output. No AVB keys or flashing.
set -Eeuo pipefail
export LC_ALL=C
umask 077
partition=vendor_dlkm
range=4,25p
group=late
if [[ ${1:-} == --system ]];then
    partition=system_dlkm
    range=1,3p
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
source "$repo/boot/android17/penguin/dlkm-image.sh"
dlkm_list "$partition" >inventory
mode=shared
if grep -Fxq 'boot_profile=penguin-standalone-v4' "$tree/senemos.txt";then mode=standalone;fi
bash "$repo/boot/android17/penguin/early-modules.sh" "$mode" >early
grep -Fxq "$(digest early)  early" "$tree/senemos.txt"
[[ $(wc -l <"$tree/modules.verified") == $(($(wc -l <early)+25)) ]]
grep -Fxq "$(digest inventory)  $group" "$tree/senemos.txt"
cp -a "$tree/$partition" fs
tail -n 25 "$tree/modules.verified" |sed -n "$range" | sed "s|  lib/modules/$release/|  |" >verified
dlkm_image "$partition" "$product" local-payload "$tree/senemos.txt"
# Also bind every module to the original kernel archive, independent of staged hashes.
sed "s|^|lib/modules/$release/|" inventory >selected
mkdir original
tar --zstd -xf "$dev/modules.tar.zst" -C original -T selected
(cd "original/lib/modules/$release";sha256sum --strict --quiet -c "$work/verified")
sed -n "s|  \\./$partition/|  |p" "$tree/SHA256SUMS" | cmp - actual
mv -Tn result "$out"
[[ ! -e result ]]
