#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run after module signing, before the final Senemos initramfs link.
set -Eeuo pipefail
export LC_ALL=C
umask 077
inspect=false
if [[ ${1:-} == --inspect ]];then
    inspect=true
    inspector=$(realpath -e "$2")
    adapter=$(realpath -e "$3")
    shift 3
fi
if [[ $# == 8 ]];then
    set -- "${UKE_PENGUIN_INPUT_SHA256:?Missing pinned PenguinOS manifest}" "$@"
fi
[[ $# == 9 ]] || {
    echo "Usage: $0 [--inspect INSPECTOR ARM64_ADAPTER] INPUT_PIN GEN_INIT_CPIO TREE MODULE_ROOT DER_CERT RELEASE INPUTS CHILD_PIN NEW_OUTPUT" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
repo=$(realpath -e "$here/../../..")
gen=$(realpath -e "$2")
tree=$(realpath -e "$3")
modules=$(realpath -e "$4")
cert=$(realpath -e "$5")
release=$6
inputs=$(realpath -e "$7")
pin=$8
out=$(realpath -e "$(dirname "$9")")/$(basename "$9")
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ && ${modules##*/} == "$release" ]]
[[ $1 =~ ^[0-9a-f]{64}$ && $pin =~ ^[0-9a-f]{64}$ && ! -e $out && ! -L $out ]]
work=$(mktemp -d "${out}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" | cut -d' ' -f1; }
for input in SHA256SUMS init fstab.qcom vbmeta_system.img;do
    [[ -s $inputs/$input && -f $inputs/$input && ! -L $inputs/$input ]]
done
[[ $(stat -c%s "$inputs/init") -le 33554432 && $(stat -c%s "$inputs/fstab.qcom") -le 65536 ]]
[[ $(stat -c%s "$inputs/vbmeta_system.img") -le 8192 && $(stat -c%s "$inputs/SHA256SUMS") -le 512 ]]
cp "$inputs"/{SHA256SUMS,init,fstab.qcom,vbmeta_system.img} .
[[ $(digest SHA256SUMS) == "$1" ]]
sha256sum init fstab.qcom vbmeta_system.img |cmp - SHA256SUMS
[[ $(digest vbmeta_system.img) == "$pin" ]]
[[ $(digest fstab.qcom) == cc64f4adc5796f1c5f681d69e2fc76f904c1859c8148264f7ae95fce1c642691 ]]
file init |grep -q 'ARM aarch64.*statically linked.*Android 37'
[[ $(od -An -tu4 --endian=big -j120 -N4 vbmeta_system.img | xargs) == 0 ]]
case $(od -An -tu4 --endian=big -j28 -N4 vbmeta_system.img | xargs) in
    1) bits=2048 ;;
    2) bits=4096 ;;
    *) exit 1 ;;
esac
source "$repo/boot/image/axion-avb-signatures.sh"
verify_avb_rsa vbmeta_system.img "$bits" child.pub
if [[ $inspect == true ]];then
    config=$modules/config
else
    [[ $(uname -m) == aarch64 && $gen == */usr/gen_init_cpio ]]
    config=${gen%/usr/gen_init_cpio}/.config
    [[ $(<"${gen%/usr/gen_init_cpio}/include/config/kernel.release") == "$release" ]]
    g++ -std=c++20 -O2 -Wall -Wextra -Werror -static -s -ffunction-sections -fdata-sections \
        -Wl,--gc-sections "$here/../uke-boot-dispatch.cpp" "$here/../unified-payload.cpp" \
        -lsodium -lz -o adapter
    adapter=$work/adapter
    inspector=$adapter
fi
[[ -s $config ]]
for opt in MODULE_SIG_FORCE INITRAMFS_FORCE ARM64_4K_PAGES ANDROID_BINDER_IPC ANDROID_BINDERFS \
           SCSI_UFS_CRYPTO FS_ENCRYPTION_INLINE_CRYPT SECURITY_SELINUX DM_VERITY_FEC;do
    grep -Fxq "CONFIG_$opt=y" "$config"
done
while read -r option;do
    if ! grep -Fxq "$option" "$config";then echo "$option";fi
done <"$repo/kernel/configs/features/uke-android17.config" >missing
if [[ -s missing && $inspect == false ]];then cat missing >&2;exit 1;fi
for tool in stage-boot-modules prepare-android-first-stage;do
    rustc --edition=2021 -D warnings "$repo/tools/build/$tool.rs" -o "$tool"
done
(cd "$modules";find kernel -type f -print0 |sort -z|xargs -0 -r sha256sum) >modules.sha256
jq -n --arg release_id "$release" --arg module_inventory_sha256 "$(digest modules.sha256)" \
    --arg module_certificate_sha256 "$(digest "$cert")" \
    '{schema_version:1,architecture:"aarch64",$release_id,$module_inventory_sha256,$module_certificate_sha256}' >storage.json
./stage-boot-modules first-stage-wrapped "$tree" "$tree/native-profile/tests/kernel-module-signatures-contract.sh" \
    "$modules" modules.sha256 "$cert" storage.json "$here/uke-android17.modules" staged
{
    for dir in dev proc sys run tmp mnt metadata debug_ramdisk second_stage_resources first_stage_ramdisk;do
        echo "dir /$dir 0755 0 0"
    done
    echo 'file /init init 0750 0 0'
} >generic.list
"$gen" -t 0 generic.list |gzip -n >generic.gz
./prepare-android-first-stage --assemble "$gen" "$inspector" generic.gz "$(digest generic.gz)" \
    fstab.qcom "$(digest fstab.qcom)" staged "$release" android
mkdir result
jq -e --slurpfile s storage.json --arg input "$1" --arg init "$(digest init)" --arg vbmeta "$pin" \
    --argjson inspect "$inspect" --rawfile missing missing '
    select(.release_id==$s[0].release_id and (.first_stage_module_names|length)==35) |
    . + $s[0] + {profile_id:"penguin-uke-senemos",android_api:37,device:"uke",
        storage_admission:"uke-separate-fedora-v1",persist_block_readonly:true,
        metadata_encryption:"wrappedkey_v0",input_manifest_sha256:$input,init_sha256:$init,
        vbmeta_system_sha256:$vbmeta,missing_android_config:($missing|split("\n")|map(select(length>0))),
        evidence_class:(if $inspect then "inspection" else "prelink" end)}
' android/android-ramdisk.json >result/android-ramdisk.json
cp result/android-ramdisk.json android/
bash "$here/stage-systemd-first-stage.sh" --prelink "$adapter" "$inspector" android \
    vbmeta_system.img "$pin" "$release" fragment
dir=fragment/usr/lib/uke-shared-android
"$inspector" --verify-dualboot-android "$dir/manifest" "$dir/first-stage.cpio.gz" vbmeta_system.img
if [[ $inspect == false ]];then mv fragment result/;fi
mv -nT result "$out"
[[ ! -e result ]]
