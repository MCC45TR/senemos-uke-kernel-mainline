#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC regression against a synchronized repo store and private inputs.
# The temporary output is a mixed-source guest, never an installable build.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_TERMINAL_PROMPT=0
[[ $# == 7 ]] || { echo "Usage: $0 ANDROID_ROOT PRODUCT_OUT UKE_REFERENCE TRANSPORT FIRMWARE VENDOR_SH NEW_GUEST_DIR" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
android=$(realpath -e "$1")
product=$(realpath -e "$2")
reference=$(realpath -e "$3")
transport=$(realpath -e "$4")
firmware=$(realpath -e "$5")
vendor_shell=$(realpath -e "$6")
dest=$(realpath -e "$(dirname "$7")")/$(basename "$7")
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
bash "$here/qtee.sh" prepare "$transport" "$firmware" "$android/device/uke/senemos-storage" vendor/uke/qtee
reject bash "$here/qtee.sh" prepare "$transport" "$firmware" "$android/device/uke/senemos-storage" vendor/uke/qtee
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
copies=$(sed -n 's|^PRODUCT_COPY_FILES += \(vendor/uke/qtee/vendor/firmware/.*:\)$(TARGET_COPY_OUT_VENDOR)/|\1vendor/|p' save/4.next |paste -sd' ')
[[ $(wc -w <<<"$copies") == 5 ]]
sed -E -e "s#^PRODUCT_COPY_FILES='#PRODUCT_COPY_FILES='$copies #" \
    -e '/^PRODUCT_COPY_FILES=/s#device/uke/senemos-storage/vendor/etc/init/hw/init.qti.kernel.rc:#vendor/uke/qtee/vendor/etc/init/hw/init.qti.kernel.rc:#' \
    -e "s/^BUILDING_(VENDOR|ODM)_IMAGE=''$/BUILDING_\\1_IMAGE='true'/" \
    -e "s/^PRODUCT_PACKAGES='/PRODUCT_PACKAGES='libqcomtee libminkadaptor libukeqtee-client /" \
    -e "s#^BOARD_VENDOR_SEPOLICY_DIRS='#BOARD_VENDOR_SEPOLICY_DIRS='vendor/uke/qtee/sepolicy #" \
    -e '/^PRODUCT_COPY_FILES=/s#vendor/xiaomi/sm8635-common/proprietary/(vendor/etc/(ueventd|init/android.hardware.(gatekeeper|security.keymint)-service-qti)[.]rc:)#vendor/uke/qtee/\1#g' \
    "$original" >vendor.vars
"${verify[@]}" --vendor vendor.vars
reject "${verify[@]}" vendor.vars
sed 's#vendor/uke/qtee/vendor/firmware/qcom/gen71100_gmu.bin:#invalid:#' vendor.vars >invalid
reject "${verify[@]}" --vendor invalid
sed 's#vendor/uke/qtee/vendor/etc/init/hw/init.qti.kernel.rc:#invalid:#' vendor.vars >invalid
reject "${verify[@]}" --vendor invalid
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
    attribute file_type;
    attribute vendor_file_type;
    type kernel;
    class system { firmware_load };
    attribute fs_type;
    attribute sysfs_type;
    type vendor_hal_gatekeeper_qti;
    type vendor_hal_keymint_qti;
    class file { getattr open read };
    class lnk_file { getattr read };
    class dir { getattr open read search };
}
TE
cat "$rules/tee.te" "$rules/display.te" >>../uke.te
checkmodule -M -m -C -o ../uke.cil ../uke.te
# Drop only module dependency markers. These types are defined by the
# actual vendor CIL, and secilc resolves them with neverallow checks.
cil=vendor/etc/selinux/vendor_sepolicy.cil
sed -e '/^(typeattributeset cil_gen_require /d' -e 's/^(allow kernel vendor_uke_display_fw /(allow kernel_202604 vendor_uke_display_fw /' ../uke.cil >>"$cil"
# Parse class-qualified genfs rules with checkpolicy. Only the generated
# labels enter the Android policy. The declarations below stay local.
cat >../labels.conf <<'CONF'
class file
class dir
sid kernel
class file { read }
class dir { search }
sensitivity s0;
dominance { s0 }
level s0;
mlsconstrain file read (l1 dom l2);
type sysfs_gpu;
type vendor_sysfs_uke_tee;
type kernel;
role r;
role r types kernel;
allow kernel kernel:file read;
user u roles { r } level s0 range s0;
sid kernel u:r:kernel:s0
CONF
cat "$rules/genfs_contexts" >>../labels.conf
checkpolicy -C -M -c 30 -o ../labels.cil ../labels.conf
[[ $(grep -c '^[(]genfscon ' ../labels.cil) == 4 ]]
grep '^[(]genfscon sysfs ' ../labels.cil >>"$cil"
cat "$rules/file_contexts" >>vendor/etc/selinux/vendor_file_contexts
compile "$policy"
if cmp -s ../reference.binary "$policy";then exit 1;fi
lib=${ANDROID_LIBSEPOL_DIR:-$(dirname "$compiler")/libsepol}
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$lib/include" \
    "$repo/tests/boot-dispatch/android17-firmware-policy.cpp" \
    -Wl,--gc-sections "$lib/src/libsepol.a" -o ../policy-check
../policy-check --qtee "$policy"
reject ../policy-check --qtee ../reference.binary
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
install -m755 "$vendor_shell" vendor/bin/sh
install -m755 "$reference/graphics/vendor/bin/toolbox" vendor/bin/toolbox
install -m600 "$reference/services/vendor/build.prop" vendor/build.prop
install -m600 "$reference/services/odm/etc/build.prop" odm/etc/build.prop
git --no-replace-objects --git-dir="$android/.repo/projects/$v.git" \
    show HEAD:proprietary/odm/etc/ueventd.rc >odm/etc/ueventd.rc
sha256sum --strict --quiet -c - <<'SUM'
fabea82e0a3b5aa243f63486a556cc575945ff52632452ecfbe4bff44419902f  odm/etc/build.prop
23205642da85c49bb3fc5216fc702ebcd6fbbb6faad853400b5c9de3ffd3694c  odm/etc/ueventd.rc
fdde0368bfe7912da60fdb485aeed3a48d9a61241b20983f657e1389204feeca  vendor/bin/sh
fc09233acccd194bc48a7b4d12761f1f567cd7b94600dc5ba818311208630e77  vendor/bin/toolbox
4efbc42da4b1cb90a9e8d28cc5ed3e583049bc810c01016cb9865e4342f4a825  vendor/build.prop
SUM
cp vendor/firmware/qcom/gen71100_zap.mbn ../good
echo X >>vendor/firmware/qcom/gen71100_zap.mbn
reject bash "$here/qtee.sh" verify .
mv ../good vendor/firmware/qcom/gen71100_zap.mbn
bash "$here/qtee.sh" verify .
mv "vendor/$keymaster" ../original
cp vendor/lib64/android.hardware.keymaster@4.0.so "vendor/$keymaster"
reject bash "$here/qtee.sh" verify .
mv ../original "vendor/$keymaster"
for path in etc/init/qseecomd.rc lib64/libQSEEComAPI.so lib64/libqtikeymint.so \
            lib64/libminkdescriptor.so lib64/hw/libqtigatekeeper.so;do
    cp "vendor/$path" ../original
    echo X >>"vendor/$path"
    reject bash "$here/qtee.sh" verify .
    grep -Fq "$path: FAILED" refusal
    mv ../original "vendor/$path"
done
ctx=vendor/etc/selinux/vendor_file_contexts
for node in /dev/block/platform/soc/1d84000.ufshc/by-name/ssd '/dev/ufs-bsg.*' /dev/0:0:0:49476 /dev/0:0:0:4;do
    cp "$ctx" ../original
    awk -v node="$node" '$1!=node' ../original >"$ctx"
    reject bash "$here/qtee.sh" verify .
    grep -Fq 'missing or conflicting UFS listener label' refusal
    mv ../original "$ctx"
done
for selector in '' 'vendor.gatekeeper.is_security_level_spu=1';do
    cp vendor/build.prop ../original
    sed -i '/^vendor[.]gatekeeper[.]is_security_level_spu=/d' vendor/build.prop
    printf '%s\n' "$selector" >>vendor/build.prop
    reject bash "$here/qtee.sh" verify .
    grep -Fq 'missing or conflicting Gatekeeper selector' refusal
    mv ../original vendor/build.prop
done
for change in '/kgsl-3d0\/uevent" file/d' 's|/drm" dir (u object_r sysfs_gpu|/drm" (u object_r sysfs_gpu|';do
    cp "$cil" ../original
    sed -i "$change" "$cil"
    reject bash "$here/qtee.sh" verify .
    mv ../original "$cil"
done
sha256sum -c --strict --quiet policy.sha256
bash "$here/qtee.sh" verify .
echo 'PASS matching base policy, new Android policy and wrong Keymaster refusal'
bash "$repo/tests/boot-dispatch/android17-penguin-qtee-images.sh" \
    "$PWD" "$android/device/uke/senemos-storage" "$product" "$android"
cd ..
mv -nT guest "$dest"
[[ ! -e guest ]]
