#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC test with the same ROM prelink and geometry as the boot candidate.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && $EUID != 0 ]] || {
    echo "Usage: $0 DISPATCHER GEOMETRY GEOMETRY_SHA256 PRELINK PRELINK_SHA256" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
tool=$here/../../tools/boot/prepare-android-metadata.sh
dispatcher=$(realpath -e "$1")
geometry=$(realpath -e "$2")
prelink=$(realpath -e "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest(){ sha256sum <"$1" |cut -d' ' -f1; }

reject(){
    if bash "$tool" "$@" >refusal.log 2>&1;then echo "unexpected success" >&2;exit 1;fi
}
bash "$tool" "$geometry" "$3" "$prelink" "$5" new
(cd new;sha256sum --strict -c SHA256SUMS)
jq -e --arg g "$3" --arg p "$5" --arg image "$(digest new/metadata.img)" '
    .geometry_sha256==$g and .prelink_sha256==$p and .image_sha256==$image and
    .empty==true and .bytes==67108864 and .flash_targets==[]' new/metadata.json >/dev/null
[[ $(stat -c %a new/metadata.img) == 400 ]]
# Exercise the same storage predicate on the prepared volume, then
# verify that the existing ext4 layout would still be refused.
bash "$here/android-storage-contract.sh" "$dispatcher" fixture
mkfs.ext4 -qF -L UKE_LINUX fixture/fedora
mkfs.ext4 -qF fixture/metadata
check=("$dispatcher" --check-android-storage fixture/sys fixture/fedora fixture/userdata)
"${check[@]}" new/metadata.img
if "${check[@]}" fixture/metadata >ext4.log 2>&1;then exit 1;fi
grep -Fq 'metadata is missing the required F2FS' ext4.log
bad=$(printf '%064d' 0)
reject "$geometry" "$bad" "$prelink" "$5" bad-geometry
reject "$geometry" "$3" "$prelink" "$bad" bad-prelink
reject "$geometry" "$3" "$prelink" "$5" new
ln -s unused link
reject "$geometry" "$3" "$prelink" "$5" link
jq '.partitions.metadata*=2' "$geometry" >large.json
reject large.json "$(digest large.json)" "$prelink" "$5" wrong-size
mkdir other
cp "$prelink"/{fstab.qcom,init,vbmeta_system.img} other
sed -i '/\/metadata /s/f2fs/ext4/' other/fstab.qcom
(cd other;sha256sum init fstab.qcom vbmeta_system.img >SHA256SUMS)
reject "$geometry" "$3" other "$(digest other/SHA256SUMS)" wrong-fstab
for path in wrong-size wrong-fstab unused bad-prelink bad-geometry;do [[ ! -e $path ]];done
[[ -L link ]]
(cd new;sha256sum --strict --quiet -c SHA256SUMS)
echo "PASS empty metadata, selector, ext4 refusal, input pins, geometry and destination checks"
