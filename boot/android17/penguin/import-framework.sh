#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Rebuild verity metadata without importing the ROM kernel or vendor.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 && $EUID != 0 ]] || {
    echo "Usage: $0 TARGET_FILES_ZIP ARCHIVE_SHA256 NEW_DIRECTORY" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
source "$here/verity.sh"
[[ -f $1 && ! -L $1 && $2 =~ ^[a-f0-9]{64}$ ]]
out=$(realpath -e "$(dirname "$3")")/$(basename "$3")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
bytes=$(stat -c%s "$1")
(( bytes < 17179869184 && $(df --output=avail -B1 "$work"|tail -1)>34359738368 ))
cp --reflink=always -- "$1" "$work/target.zip"
cd "$work"
export TMPDIR=$work
echo "$2  target.zip" |sha256sum --strict -c - || {
    echo 'Target files pin mismatch' >&2
    exit 1
}
unzip -Z1 target.zip >entries
mkdir result result/ramdisk result/system result/system/bin
extract(){
    [[ $(grep -Fxc "$1" entries) == 1 ]] || {
        echo "Expected one entry for $1" >&2
        exit 1
    }
    (ulimit -f "$3";unzip -p target.zip "$1" >"$2")
    [[ -s $2 ]]
}
extract INIT_BOOT/RAMDISK/init result/ramdisk/init 32768
extract SYSTEM/bin/init result/system/bin/init 32768
for init in result/ramdisk/init result/system/bin/init;do
    readelf -h "$init" |grep -E 'Machine: +AArch64$' >/dev/null
done
extract IMAGES/vbmeta_system.img vbmeta_system.img 8
avbtool info_image --image vbmeta_system.img >child
grep -Eq '^Algorithm: +SHA256_RSA(2048|4096)$' child
awk '/Flags:/ {if($NF!="0")exit 1;f++}
     /descriptor:/ && !/Hashtree descriptor:/ {exit 1}
     /Partition Name:/ {print $NF}
     END{if(f!=4)exit 1}' child |sort |cmp - <(printf '%s\n' product system system_ext)
parts=(system system_ext product)
total=0
for p in "${parts[@]}";do
    extract "IMAGES/$p.img" "$p.img" 8122368
    n=$(stat -c%s "$p.img")
    total=$((total+n))
    (( n%4096==0 && total<=8317304832 ))
    [[ $(od -An -N4 -tx4 "$p.img"|tr -d ' ') != ed26ff3a ]]
done
avbtool verify_image --image vbmeta_system.img
debugfs -R 'cat /system/build.prop' system.img >props 2>debug.log
for prop in ro.product.system.device=uke ro.build.version.sdk=37 ro.build.version.release=17;do
    grep -Fxq "$prop" props
done
debugfs -R 'cat /system/bin/init' system.img 2>>debug.log |cmp - result/system/bin/init
for p in "${parts[@]}";do
    img=$p.img
    avbtool verify_image --image "$img"
    avbtool info_image --image "$img" >info
    awk -v p="$p" '
        /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;t++}
        /Hash Algorithm:/ {if($NF!="sha1" && $NF!="sha256")exit 1;h++}
        /Partition Name:/ {if($NF!=p)exit 1;n++}
        /Flags:/ {if($NF!="0")exit 1;f++}
        /Prop:/ {x++}
        END {if(t!=1 || n!=1 || f!=2 || h!=1 || x!=3)exit 1}' info
    penguin_check_fec "$img"
    size=$(awk '/^Original image size:/ {print $4}' info)
    [[ $size =~ ^[1-9][0-9]{1,9}$ ]]
    (( size%4096==0 && size<$(stat -c%s "$img") ))
    footer=()
    for key in os_version fingerprint security_patch;do
        name=com.android.build.$p.$key
        value=$(awk -v name="$name" '$1=="Prop:" && $2==name && $3=="->"{print $4}' info)
        [[ $value =~ ^\'[a-zA-Z0-9_./:+,-]+\'$ ]]
        value=${value:1:-1}
        [[ $key != os_version || $value == 17 ]]
        footer+=(--prop "$name:$value")
    done
    head -c "$size" "$img" >"result/$img"
    e2fsck -fn "result/$img" >"$p.fsck"
    salt=$(sha256sum <"result/$img" |cut -c1-64)
    avbtool add_hashtree_footer --image "result/$img" --partition_name "$p" \
        --hash_algorithm sha256 --block_size 4096 --fec_num_roots 2 --salt "$salt" "${footer[@]}"
    cmp -n "$size" "$img" "result/$img"
    avbtool info_image --image "result/$img" >new
    grep -Eq '^ +Hash Algorithm: +sha256$' new
    grep ' Prop: ' info|sort |cmp - <(grep ' Prop: ' new|sort)
    avbtool verify_image --image "result/$img"
    penguin_check_fec "result/$img"
done
(cd result
    sha256sum system.img system_ext.img product.img >framework.sha256
    sha256sum ramdisk/init system/bin/init >init.sha256
    printf '%s\n' "$2" >target-files.sha256
    sha256sum framework.sha256 init.sha256 target-files.sha256 >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
echo "Verified Uke framework filesystems and rebuilt SHA-256 verity. New child signature required."
