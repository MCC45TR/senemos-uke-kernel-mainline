#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Rebuild the precompiled policy for an offline Uke framework change.
# Input hardware images, their AVB descriptors and input trees remain intact.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && $EUID != 0 ]] || {
    echo "Usage: $0 ORIGINAL_PRODUCT ORIGINAL_PIN FRAMEWORK FRAMEWORK_PIN NEW_PRODUCT" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
source "$here/verity.sh"
old=$(realpath -e "$1")
new=$(realpath -e "$3")
out=$(realpath -e "$(dirname "$5")")/$(basename "$5")
compiler=$(realpath -e "${SECILC:?Set SECILC to the corresponding Android host tool}")
lib=${ANDROID_LIBSEPOL_DIR:-$(dirname "$compiler")/libsepol}
[[ ! -e $out && ! -L $out && $2 =~ ^[a-f0-9]{64}$ && $4 =~ ^[a-f0-9]{64}$ ]]
for tree in "$old" "$new";do
    [[ $out != "$tree"/* ]]
    [[ -d $tree && -z $(find "$tree" ! -type f ! -type d -print -quit) ]]
done
lists=(framework.sha256 init.sha256 policy.sha256 vendor.sha256 graphics.sha256 graphics-runtime.sha256)
# Reject incorrect pins before copying images or invoking Android tools.
(cd "$old"; [[ $(cat "${lists[@]}" |sha256sum |cut -c1-64) == "$2" ]]) || {
    echo "Original product pin mismatch" >&2
    exit 1
}
[[ $(sha256sum <"$new/SHA256SUMS" |cut -c1-64) == "$4" ]] || {
    echo "Framework pin mismatch" >&2
    exit 1
}
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export TMPDIR=$work
(( $(df -B1 --output=avail .|tail -1)>21474836480 ))
mkdir product-out
cd product-out
cp --reflink=always -r "$old"/{vendor,odm,vendor.img,odm.img,vendor-storage.json} .
for list in "${lists[@]}";do cp "$old/$list" .;done
[[ $(cat "${lists[@]}"|sha256sum|cut -c1-64) == "$2" ]]
cp --reflink=always -r "$old"/{system,system_ext,product,ramdisk,system.img,system_ext.img,product.img} .
for list in "${lists[@]}";do sha256sum --quiet --strict -c "$list";done
bash "$here/verify-storage.sh" --qtee . >../checked.json
cmp ../checked.json vendor-storage.json
avbtool verify_image --image odm.img
penguin_check_fec odm.img
policy=odm/etc/selinux/precompiled_sepolicy
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$lib/include" \
    "$here/../../../tests/boot-dispatch/android17-firmware-policy.cpp" \
    -Wl,--gc-sections "$lib/src/libsepol.a" -o ../policy-check
compile(){
    local p prefix key file
    local -a extra
    for p in system system_ext product;do
        key=$p prefix='' extra=()
        if [[ $p == system ]];then key=plat;prefix=/system;extra=(plat_sepolicy_genfs_202604.cil);fi
        mkdir -p "$p/etc/selinux/mapping"
        for file in mapping/202604.cil "${key}_sepolicy.cil" "${key}_sepolicy_and_mapping.sha256" "${extra[@]}";do
            debugfs -R "cat $prefix/etc/selinux/$file" "$p.img" >"$p/etc/selinux/$file" 2>>../debugfs.log
            [[ -s $p/etc/selinux/$file ]]
        done
        file=${key}_sepolicy_and_mapping.sha256
        [[ $(stat -c%s "$p/etc/selinux/$file") == 65 ]]
        grep -Exq '[a-f0-9]{64}' "$p/etc/selinux/$file"
        if [[ $1 == original ]];then
            cmp "$p/etc/selinux/$file" "$policy.$file"
        else
            cp "$p/etc/selinux/$file" "$policy.$file"
        fi
    done
    "$compiler" -m -M true -G -c 30 -o "../$1.policy" -f /dev/null \
        system/etc/selinux/{plat_sepolicy.cil,mapping/202604.cil} \
        system_ext/etc/selinux/{system_ext_sepolicy.cil,mapping/202604.cil} \
        product/etc/selinux/{product_sepolicy.cil,mapping/202604.cil} \
        vendor/etc/selinux/{plat_pub_versioned.cil,vendor_sepolicy.cil} \
        odm/etc/selinux/odm_sepolicy.cil system/etc/selinux/plat_sepolicy_genfs_202604.cil
    ../policy-check --qtee "../$1.policy"
}
compile original
cmp ../original.policy "$policy"
cp --reflink=always "$new"/{system.img,system_ext.img,product.img,framework.sha256,init.sha256,target-files.sha256,SHA256SUMS} .
cp "$new/ramdisk/init" ramdisk/init
cp "$new/system/bin/init" system/bin/init
echo "$4  SHA256SUMS" |sha256sum --strict -c -
sha256sum framework.sha256 init.sha256 target-files.sha256 |cmp - SHA256SUMS
[[ $(stat -c%s target-files.sha256) == 65 ]]
grep -Exq '[a-f0-9]{64}' target-files.sha256
sha256sum ramdisk/init system/bin/init |cmp - init.sha256
sha256sum system.img system_ext.img product.img |cmp - framework.sha256
mv SHA256SUMS imported.sha256
compile updated
cp ../updated.policy "$policy"
# Work only in the private reflink. Recreate the four regular files with
# their original owner, mode and exact security labels, including NUL.
avbtool info_image --image odm.img >../info
grep -Eq '^ +Partition Name: +odm$' ../info
grep -Eq '^ +Hash Algorithm: +sha256$' ../info
avbtool erase_footer --image odm.img
e2fsck -fn odm.img >../before.fsck
check_file(){
    debugfs -R "stat $1" odm.img 2>>../debugfs.log >../stat
    grep -Eq 'Type: +regular +Mode: +0644 ' ../stat
    grep -Eq '^User: +0 +Group: +0 ' ../stat
    grep -Eq '^Links: +1 ' ../stat
    debugfs -R "cat $1" odm.img 2>>../debugfs.log |cmp - "$2"
}
for file in "$policy" "$policy".{plat,system_ext,product}_sepolicy_and_mapping.sha256;do
    path=${file#odm}
    check_file "$path" "$old/$file"
    debugfs -R "ea_get -f ../label $path security.selinux" odm.img 2>>../debugfs.log
    [[ -s ../label ]]
    {
        echo 'set_current_time 1230768000'
        echo "rm $path"
        echo "write $file $path"
        echo "sif $path mode 0100644"
        echo "ea_set -f ../label $path security.selinux"
    } >../changes
    debugfs -w -f ../changes odm.img >>../debugfs.log 2>&1
    check_file "$path" "$file"
    debugfs -R "ea_get -f ../readback $path security.selinux" odm.img 2>>../debugfs.log
    cmp ../label ../readback
    rm ../label ../readback
done
e2fsck -fn odm.img >../after.fsck
fingerprint=$(awk '/Prop: com[.]android[.]build[.]odm[.]fingerprint ->/{print $4}' ../info)
[[ $fingerprint =~ ^\'[a-zA-Z0-9_./:+,-]+\'$ ]]
salt=$(sha256sum <odm.img|cut -c1-64)
avbtool add_hashtree_footer --image odm.img --partition_name odm \
    --hash_algorithm sha256 --block_size 4096 --fec_num_roots 2 --salt "$salt" \
    --prop com.android.build.odm.os_version:17 --prop "com.android.build.odm.fingerprint:${fingerprint:1:-1}"
avbtool info_image --image odm.img >../new-info
grep ' Prop: ' ../info|sort|cmp - <(grep ' Prop: ' ../new-info|sort)
avbtool verify_image --image odm.img
penguin_check_fec odm.img
cut -c67- policy.sha256 |xargs sha256sum >../updated
mv ../updated policy.sha256
bash "$here/verify-storage.sh" --qtee . >vendor-storage.json
sha256sum vendor.img odm.img vendor-storage.json >vendor.sha256
cmp vendor.img "$old/vendor.img"
total=$(stat -c%s {system,system_ext,product,vendor,odm}.img|awk '{s+=$1}END{printf "%.0f",s+34119680}')
(( total<=8317304832 ))
cd ..
mv -nT product-out "$out"
[[ ! -e product-out ]]
echo "Verified paired policy and vendor storage. Projected seven-partition bytes: $total"
