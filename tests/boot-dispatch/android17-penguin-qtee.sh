#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC regression against a synchronized repo store and private inputs.
# The temporary output is a mixed-source guest, never an installable build.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_TERMINAL_PROMPT=0
[[ $# == 5 ]] || { echo "Usage: $0 ANDROID_ROOT PRODUCT_OUT UKE_REFERENCE TRANSPORT NEW_GUEST_DIR" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
android=$(realpath -e "$1")
product=$(realpath -e "$2")
reference=$(realpath -e "$3")
transport=$(realpath -e "$4")
dest=$(realpath -e "$(dirname "$5")")/$(basename "$5")
[[ ! -e $dest && ! -L $dest ]]
(( $(df --output=avail -B1 "$(dirname "$dest")"|tail -1) > 48000000000 ))
here=$repo/boot/android17/penguin
lock=$repo/boot/initramfs/android/evolutionx-uke-20260821-qtee.json
compiler=$(realpath -e "$(command -v "${SECILC:-secilc}")")
formatter=$(realpath -e "$(command -v "${BPFMT:-bpfmt}")")
tmp=$(mktemp -d "$(dirname "$dest")/.penguin-qtee.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
reject() {
    if "$@" >refusal 2>&1;then echo "Unexpected success: $*" >&2;exit 1;fi
}
checkout() {
    local project=$1 path=$2
    mkdir -p "$project/$(dirname "$path")"
    git --no-replace-objects --git-dir="$android/.repo/projects/$project.git" show "HEAD:$path" > "$project/$path"
}
v=vendor/xiaomi/sm8635-common
keymaster=lib64/android.hardware.keymaster@4.1.so
jq -er '.transport|(.vendor_files|keys[]),(.listener_files|keys[]|"lib64/"+.)' "$lock" > paths
while read -r path;do
    if [[ $path != "$keymaster" ]];then checkout "$v" "proprietary/vendor/$path";fi
done <paths
checkout "$v" proprietary/vendor/etc/ueventd.rc
checkout hardware/interfaces keymaster/4.1/Android.bp
mkdir -p vendor/uke save device/uke/penguin
cp "$android/device/uke/penguin/aospa_uke_senemos.mk" device/uke/penguin/
bash "$here/qtee.sh" prepare "$transport" vendor/uke/qtee
reject bash "$here/qtee.sh" prepare "$transport" vendor/uke/qtee
reset_inputs() {
    local n
    for n in 0 3 4;do cp "$android/.repo/uke-penguin-overlay/$n" "save/$n.next";done
}
reset_inputs
bash "$here/qtee.sh" apply save
"$formatter" -o vendor/uke/qtee/Android.bp >/dev/null
"$formatter" -o save/3.next >/dev/null
grep -Fxq '    name: "libukeqtee-client",' save/3.next
grep -Fxq 'BOARD_VENDOR_SEPOLICY_DIRS += vendor/uke/qtee/sepolicy' save/0.next
grep -Fq 'vendor/uke/qtee/vendor/etc/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc' save/4.next
grep -Fxq 'PRODUCT_BUILD_VENDOR_IMAGE := true' save/30.next
grep -Fxq 'PRODUCT_BUILD_ODM_IMAGE := true' save/30.next
if grep -E '^PRODUCT_BUILD_.*:= true$' save/30.next |grep -Ev '^PRODUCT_BUILD_(ODM|VENDOR)_IMAGE ';then exit 1;fi
# Model only the changed dumpvars fields using an actual framework build.
# The full builder checks its live dump separately before running Ninja.
verify=(bash "$here/../lineage/verify-product.sh" --penguin)
original=$android/.repo/uke-penguin.vars
"${verify[@]}" "$original"
reject "${verify[@]}" --vendor "$original"
sed -E -e "s/^BUILDING_(VENDOR|ODM)_IMAGE=''$/BUILDING_\\1_IMAGE='true'/" \
    -e "s/^PRODUCT_PACKAGES='/PRODUCT_PACKAGES='libqcomtee libminkadaptor libukeqtee-client /" \
    -e "s#^BOARD_VENDOR_SEPOLICY_DIRS='#BOARD_VENDOR_SEPOLICY_DIRS='vendor/uke/qtee/sepolicy #" \
    -e '/^PRODUCT_COPY_FILES=/s#vendor/xiaomi/sm8635-common/proprietary/(vendor/etc/(ueventd|init/android.hardware.(gatekeeper|security.keymint)-service-qti)[.]rc:)#vendor/uke/qtee/\1#g' \
    "$original" >vendor.vars
"${verify[@]}" --vendor vendor.vars
reject "${verify[@]}" vendor.vars
for key in BOOT VBMETA USERDATA VENDOR_BOOT VENDOR_DLKM;do
    sed "s/^BUILDING_${key}_IMAGE=''$/BUILDING_${key}_IMAGE='true'/" vendor.vars >invalid
    reject "${verify[@]}" --vendor invalid
done
sed 's/libukeqtee-client //g' vendor.vars >invalid
reject "${verify[@]}" --vendor invalid
sed 's#vendor/uke/qtee/vendor/etc/ueventd.rc:#unexpected:#' vendor.vars >invalid
reject "${verify[@]}" --vendor invalid
reset_inputs
mv "$v/proprietary/vendor/lib64/librpmb.so" original
touch "$v/proprietary/vendor/lib64/librpmb.so"
reject bash "$here/qtee.sh" apply save
mv original "$v/proprietary/vendor/lib64/librpmb.so"
touch "$v/proprietary/vendor/$keymaster"
reject bash "$here/qtee.sh" apply save
unlink "$v/proprietary/vendor/$keymaster"
bash "$here/qtee.sh" apply save
echo 'PASS Android source inputs, Blueprint syntax, listener digest and collision controls'

# Reproduce the input policy before adding the source rules. The Android
# libsepol netlink configuration bits are part of the byte comparison.
mkdir guest
cd guest
cp --reflink=auto "$product"/{framework.sha256,init.sha256,policy.sha256} .
for list in framework.sha256 init.sha256 policy.sha256;do
    while read -r digest file;do
        [[ $digest =~ ^[0-9a-f]{64}$ && $file != *..* && $file =~ ^((system|system_ext|product)[.]img|(ramdisk|system/bin)/init|(vendor|odm)/etc/selinux/[a-zA-Z0-9._-]+)$ ]]
        [[ -f $product/$file && ! -L $product/$file ]]
        mkdir -p "$(dirname "$file")"
        cp --reflink=auto "$product/$file" "$file"
    done < "$list"
    sha256sum --strict -c --quiet "$list"
done
for part in system system_ext product;do
    prefix= key=$part extra=()
    if [[ $part == system ]];then prefix=/system;key=plat;extra=(plat_sepolicy_genfs_202604.cil);fi
    mkdir -p "$part/etc/selinux/mapping"
    for file in mapping/202604.cil "${key}_sepolicy.cil" "${key}_sepolicy_and_mapping.sha256" "${extra[@]}";do
        debugfs -R "cat $prefix/etc/selinux/$file" "$part.img" >"$part/etc/selinux/$file" 2>>../debugfs.log
        [[ -s $part/etc/selinux/$file ]]
    done
done
compile() {
    "$compiler" -m -M true -G -c 30 -o "$1" -f /dev/null \
        system/etc/selinux/{plat_sepolicy.cil,mapping/202604.cil} \
        system_ext/etc/selinux/{system_ext_sepolicy.cil,mapping/202604.cil} \
        product/etc/selinux/{product_sepolicy.cil,mapping/202604.cil} \
        vendor/etc/selinux/{plat_pub_versioned.cil,vendor_sepolicy.cil} \
        odm/etc/selinux/odm_sepolicy.cil system/etc/selinux/plat_sepolicy_genfs_202604.cil
}
policy=odm/etc/selinux/precompiled_sepolicy
compile ../reference.binary
cmp ../reference.binary "$policy"
rules=../vendor/uke/qtee/sepolicy
cat >../uke.te <<'TE'
module uke 1.0;
require {
    attribute fs_type;
    attribute sysfs_type;
    type vendor_hal_gatekeeper_qti;
    type vendor_hal_keymint_qti;
    class file { getattr open read };
    class lnk_file { getattr read };
    class dir { getattr open read search };
}
TE
cat "$rules/tee.te" >>../uke.te
checkmodule -M -m -C -o ../uke.cil ../uke.te
# Drop only module dependency markers. These types are defined by the
# actual vendor CIL, and secilc resolves them with neverallow checks.
cil=vendor/etc/selinux/vendor_sepolicy.cil
sed '/^(typeattributeset cil_gen_require /d' ../uke.cil >>"$cil"
awk '/^genfscon / {
    if ($2!="sysfs" || $4!="u:object_r:vendor_sysfs_uke_tee:s0" || NF!=4)exit 1
    print "(genfscon sysfs \"" $3 "\" (u object_r vendor_sysfs_uke_tee ((s0) (s0))))"; n++
} END{if(n!=2)exit 1}' "$rules/genfs_contexts" >>"$cil"
cat "$rules/file_contexts" >>vendor/etc/selinux/vendor_file_contexts
compile "$policy"
if cmp -s ../reference.binary "$policy";then exit 1;fi
cut -c67- policy.sha256 |xargs sha256sum >../updated
mv ../updated policy.sha256
# Only this offline fixture uses a reference HIDL implementation.
while read -r sum perm label origin file;do
    [[ $origin == stock ]] || continue
    [[ $file =~ ^vendor/(lib64(/hw)?|bin/hw|etc/init)/[a-zA-Z0-9_@+.-]+$ ]]
    install -Dm"$perm" "$reference/qtee/$file" "$file"
    echo "$sum  $file" |sha256sum -c --strict --quiet -
done <"$repo/tests/boot-dispatch/android17-vm-qtee.tsv"
cp -r ../vendor/uke/qtee/vendor .
bash "$here/qtee.sh" verify .
mv "vendor/$keymaster" ../original
cp vendor/lib64/android.hardware.keymaster@4.0.so "vendor/$keymaster"
reject bash "$here/qtee.sh" verify .
mv ../original "vendor/$keymaster"
sha256sum -c --strict --quiet policy.sha256
bash "$here/qtee.sh" verify .
echo 'PASS matching base policy, new Android policy and wrong Keymaster refusal'
cd ..
mv -nT guest "$dest"
[[ ! -e guest ]]
