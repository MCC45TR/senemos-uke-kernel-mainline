#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose the Android ramdisk from a trusted, signed Senemos core RPM.
# No kernel signing material, device access, AVB generation or boot writes.
set -Eeuo pipefail
export LC_ALL=C
umask 077
inspect=false
if [[ ${1:-} == --inspect ]];then inspect=true;shift;fi
product=
if [[ ${1:-} == --dlkm ]];then
    product=$(realpath -e "${2:?Missing PRODUCT_OUT}")
    [[ -f $product/system.img && -f $product/framework.sha256 ]]
    shift 2
fi
[[ $# == 10 ]] || {
    echo "Usage: $0 [--inspect] [--dlkm PRODUCT_OUT] RPMDB CORE_RPM CORE_SHA256 KERNEL_TREE GEN_INIT_CPIO INSPECTOR INIT INIT_SHA256 FSTAB NEW_OUTPUT" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../../.." && pwd)
android=$repo/boot/initramfs/android
db=$(realpath -e "$1")
tree=$(realpath -e "$4")
gen=$(realpath -e "$5")
inspector=$(realpath -e "$6")
out=$(realpath -e "$(dirname "${10}")")/$(basename "${10}")
[[ -d $db && -x $gen && -x $inspector && ! -e $out && ! -L $out ]]
work=$(mktemp -d "${out}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum <"$1" | cut -d' ' -f1; }
copy_checked() {
    [[ -f $1 && ! -L $1 && -s $1 && $(stat -c%s "$1") -le $2 && $3 =~ ^[a-f0-9]{64}$ ]]
    cp --reflink=auto -- "$1" "$work/$4"
    [[ $(digest "$work/$4") == "$3" ]] || { echo "Digest mismatch for $4" >&2; exit 1; }
}
[[ $(df -B1 --output=avail "$work"|tail -1) -gt 3221225472 ]]
copy_checked "$2" 1073741824 "$3" core.rpm
copy_checked "$7" 33554432 "$8" init
lock=$repo/boot/android17/lineage/storage.json
[[ $(digest "$lock") == 82828bfb9413bd97e366e14976870d674116ece3d7439688eccec9c57bde6256 ]]
copy_checked "$9" 65536 "$(jq -er .first_stage_fstab_sha256 "$lock")" fstab
cd "$work"
file init | grep -q 'ARM aarch64.*statically linked.*Android 37'
rpmkeys --dbpath "$db" --checksig -v core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
info=$(rpm --dbpath "$db" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}' core.rpm)
[[ $info =~ ^senemos-uke-linux-kernel-mainline-dev-core\ aarch64\ (7\.3\.[0-9]+)\ ([1-9][0-9]*)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-${BASH_REMATCH[2]}-unstable
modules=usr/lib/modules/$release
inventory=usr/lib/senemos/kernel-updates/$release/modules.sha256
cert=usr/share/senemos/uke/$release/module-signing.x509
rpm2cpio core.rpm | cpio -id --quiet --no-absolute-filenames \
    "./$modules/kernel/*" "./$modules/config" "./$modules/modules.*" "./$inventory" "./$cert"
jq -n --arg release_id "$release" --arg module_inventory_sha256 "$(digest "$inventory")" \
    --arg module_certificate_sha256 "$(digest "$cert")" \
    '{schema_version:1,architecture:"aarch64",$release_id,$module_inventory_sha256,$module_certificate_sha256}' >storage.json
bash "$android/prepare-first-stage-modules.sh" --wrapped-keys "$tree" \
    "$tree/native-profile/tests/kernel-module-signatures-contract.sh" "$modules" "$inventory" "$cert" \
    storage.json "$android/uke-android17.modules" staged
prefix=lib/modules/$release
sed '/^#/d;/^$/d' "$android/../dracut/uke-hwkm.conf" >options
cmp options "staged/ramdisk/$prefix/modules.options"
modinfo -F parm "staged/ramdisk/$prefix/kernel/drivers/soc/qcom/qcom_ice.ko" | grep -E '^use_wrapped_keys:.*\(bool\)$' >/dev/null
{
    for dir in dev proc sys run tmp mnt metadata debug_ramdisk second_stage_resources first_stage_ramdisk;do
        echo "dir /$dir 0755 0 0"
    done
    echo 'file /init init 0750 0 0'
} >generic.list
"$gen" -t 0 generic.list | gzip -n >generic.gz
bash "$android/assemble-first-stage.sh" "$gen" "$inspector" generic.gz "$(digest generic.gz)" \
    fstab "$(digest fstab)" staged "$release" android
payload=android/first-stage.cpio.gz
gzip -dc "$payload" >archive
cpio -i --quiet --to-stdout init <archive | cmp - init
cpio -i --quiet --to-stdout first_stage_ramdisk/fstab.qcom <archive | cmp - fstab
cpio -i --quiet --to-stdout "$prefix/modules.options" <archive | cmp - options
# Verify the device and storage baseline before checking the Android additions.
for key in ARM64_4K_PAGES MODULE_SIG_FORCE INITRAMFS_FORCE QCOM_UKE_ABL_DT \
    ARM64 SECURITY_SELINUX ANDROID_BINDER_IPC ANDROID_BINDERFS ASHMEM \
    SCSI_UFS_CRYPTO SCSI_UFS_BSG BLK_DEV_BSG FS_ENCRYPTION_INLINE_CRYPT \
    BLK_INLINE_ENCRYPTION F2FS_FS_SECURITY FS_VERITY DM_VERITY_FEC \
    HW_RANDOM_ARM_SMCCC_TRNG;do
    grep -Fxq "CONFIG_$key=y" "$modules/config" || { echo "Missing CONFIG_$key" >&2;exit 1; }
done
fragment=$repo/kernel/configs/features/uke-android17.config
[[ -s $fragment ]]
while read -r opt;do
    if ! grep -Fxq "$opt" "$modules/config";then echo "$opt";fi
done <"$fragment" >missing
if [[ -s missing && $inspect == false ]];then
    echo "Signed kernel lacks required Android settings:" >&2
    cat missing >&2
    exit 1
fi
mkdir result
kind=core-payload
if [[ $inspect == true ]];then kind=inspection;else install -m400 "$payload" result/;fi
jq -e --slurpfile storage storage.json --rawfile missing missing --arg kind "$kind" \
    --arg core "$3" --arg init "$8" --arg config "$(digest "$modules/config")" \
    --arg sha "$(digest "$payload")" --arg modules "$(digest staged/ramdisk.sha256)" '
    select(.release_id==$storage[0].release_id and .payload_sha256==$sha and
        .module_ramdisk_sha256==$modules and (.first_stage_module_names|length)==35) |
    . + $storage[0] + {profile_id:"penguin-uke-senemos",android_api:37,device:"uke",
        evidence_class:$kind,core_rpm_sha256:$core,init_sha256:$init,kernel_config_sha256:$config,
        missing_android_config:($missing|split("\n")|map(select(length>0))),
        metadata_encryption:"wrappedkey_v0"}
' android/android-ramdisk.json >result/android-ramdisk.json
cp staged/{modules,ramdisk}.sha256 result/
if [[ -n $product ]];then
    source "$repo/boot/android17/penguin/dlkm-image.sh"
    # Verify the complete dependency graph against the same RPM and
    # certificate before splitting it at Android's two load boundaries.
    sed 's/\.zst$//' "$android/uke-android17.modules" >early
    dlkm_list system_dlkm >system
    dlkm_list vendor_dlkm >late
    cat early system late >order
    [[ $(wc -l <order) == 60 ]]
    sed 's/$/.zst/' order >all.modules
    bash "$android/prepare-first-stage-modules.sh" --wrapped-keys "$tree" \
        "$tree/native-profile/tests/kernel-module-signatures-contract.sh" "$modules" "$inventory" "$cert" \
        storage.json all.modules complete
    all=$work/complete/ramdisk/$prefix
    cmp order "$all/modules.load"
    cmp options "$all/modules.options"
    (cd "$all";sha256sum --strict --quiet -c "$work/staged/modules.sha256")
    check_module_order 60 order "$all/modules.dep"
    {
        echo "release=$release"
        echo "$3  core.rpm"
        sha256sum storage.json complete/modules.sha256 staged/ramdisk.sha256 early system late
    } >source.txt
    cp complete/modules.sha256 result/all-modules.sha256
    for partition in system_dlkm vendor_dlkm;do
        mkdir "$partition"
        (
            cd "$partition"
            dest=fs/lib/modules
            if [[ $partition == vendor_dlkm ]];then dest+=/uke-display;fi
            dlkm_list "$partition" >inventory
            install -Dm644 inventory "$dest/modules.load"
            while read -r path;do
                install -Dm644 "$all/$path" "$dest/$path"
                (cd "$all";sha256sum "$path") >>verified
            done <inventory
            # Earlier groups are already loaded. Keep all local edges.
            awk 'NR==FNR {keep[$1]=1;next}
                 {p=$1;sub(/:$/,"",p);if(keep[p]) {
                     printf "%s",$1;for(i=2;i<=NF;i++) if(keep[$i]) printf " %s",$i;print ""
                 }}' inventory "$all/modules.dep" >"$dest/modules.dep"
            touch "$dest"/modules.{alias,blocklist,options,preloaded,softdep}
            dlkm_image "$partition" "$product" "$kind" "$work/source.txt"
            cd result
            sha256sum --strict --quiet -c SHA256SUMS
            receipt=${partition/_/-}.txt
            { cat "$receipt";sha256sum "$partition.img"; } >"$work/result/$receipt"
            if [[ $inspect == false ]];then mv "$partition.img" "$work/result/";fi
        )
    done
fi
(cd result;sha256sum * >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
