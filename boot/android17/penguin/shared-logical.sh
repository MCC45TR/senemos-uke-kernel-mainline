#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline Linux staging only. Never emit whole-device images or write slots.
set -Eeuo pipefail
umask 077
export LC_ALL=C
mode=shared
if [[ ${1:-} == --check-product ]];then mode=product;shift;fi
if ! [[ ( $mode == product && $# == 4 ) || ( $mode == shared && $# == 11 ) ]];then
    echo "Usage: $0 [--check-product] PRODUCT VENDOR_PIN PRELINK INPUT_PIN [RPMDB CORE_RPM CORE_PIN TREE GEN_INIT_CPIO INSPECTOR NEW_DIR]" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
source "$here/verity.sh"
product=$(realpath -e "$1")
inputs=$(realpath -e "$3")
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
[[ $2 =~ ^[0-9a-f]{64}$ && $4 =~ ^[0-9a-f]{64}$ ]]
[[ $(digest "$product/vendor.sha256") == "$2" && $(digest "$inputs/SHA256SUMS") == "$4" ]]
(cd "$inputs";sha256sum init fstab.qcom vbmeta_system.img |cmp - SHA256SUMS)
cmp "$inputs/init" "$product/ramdisk/init"
if [[ $mode == shared ]];then
    db=$(realpath -e "$5")
    core=$(realpath -e "$6")
    [[ $7 =~ ^[0-9a-f]{64}$ && $(digest "$core") == "$7" ]]
    tree=$(realpath -e "$8")
    gen=$(realpath -e "$9")
    inspector=$(realpath -e "${10}")
    out=$(realpath -e "$(dirname "${11}")")/$(basename "${11}")
    [[ ! -e $out && ! -L $out ]]
    work=$(mktemp -d "$out.work.XXXXXXXX")
else
    work=$(mktemp -d)
fi
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export TMPDIR=$work
[[ $(df -B1 --output=avail .|tail -1) -gt 21474836480 ]]
if [[ $mode == shared ]];then
    # Require a signed RPM whose actual Image contains the reviewed child
    # digest, init, fstab, selector and matching signed module controls.
    bash "$repo/tests/boot-dispatch/android17-penguin-linked.sh" "$db" "$core" "$7" "$inputs" "$4"
fi
init_sha=$(digest "$inputs/init")
child_sha=$(digest "$inputs/vbmeta_system.img")
bash "$here/prepare-prelink-inputs.sh" "$product" "$init_sha" "$inputs/fstab.qcom" \
    "$inputs/vbmeta_system.img" "$child_sha" checked
cmp checked/SHA256SUMS "$inputs/SHA256SUMS"
mkdir result
parts=(system system_ext product vendor odm)
total=0
for p in "${parts[@]}";do
    f=$product/$p.img
    [[ -f $f && ! -L $f ]]
    bytes=$(stat -c%s "$f")
    total=$((total+bytes))
    (( bytes>0 && bytes%4096==0 && total+34119680<=8317304832 ))
    cp --reflink=auto --sparse=always "$f" "result/$p.img"
done
(cd result;sha256sum system.img system_ext.img product.img |cmp - "$product/framework.sha256")
bash "$here/verify-storage.sh" --qtee "$product" >storage.json
cmp storage.json "$product/vendor-storage.json"
(cd result;sha256sum vendor.img odm.img;printf '%s  vendor-storage.json\n' "$(digest ../storage.json)") >vendor.sha256
[[ $(digest vendor.sha256) == "$2" ]]
# Reject the known duplicate HAL even if a caller reviewed both image hashes.
debugfs -R 'ls -p /etc/vintf/manifest' result/vendor.img >fragments 2>debug.log
grep -Fq '/android.hardware.lights-service.xiaomi.xml/' fragments
if grep -Fq '/vendor.qti.hardware.lights.service.xml/' fragments;then
    echo 'Conflicting ILights/default services' >&2
    exit 1
fi
cp checked/vbmeta_system.img result/
(cd result;avbtool verify_image --image vbmeta_system.img)
for p in "${parts[@]}";do
    img=result/$p.img
    avbtool info_image --image "$img" |awk -v part="$p" '
        /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;d++}
        /Flags:/ {if($NF!="0")exit 1;f++}
        /Partition Name:/ {if($NF!=part)exit 1;n++}
        /Hash Algorithm:/ {if($NF!="sha256")exit 1;h++}
        END {if(d!=1 || f!=2 || n!=1 || h!=1)exit 1}'
    avbtool verify_image --image "$img"
    penguin_check_fec "$img"
done
if [[ $mode == product ]];then
    echo "Verified PenguinOS system child and five logical images ($total bytes). No kernel checked."
    exit 0
fi
bash "$here/core-first-stage.sh" --dlkm "$product" "$db" "$core" "$7" "$tree" "$gen" "$inspector" \
    "$inputs/init" "$init_sha" "$inputs/fstab.qcom" modules
(cd modules;sha256sum --strict --quiet -c SHA256SUMS)
release=$(jq -er 'select(.evidence_class=="core-payload" and .missing_android_config==[])|.release_id' modules/android-ramdisk.json)
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ ]]
rpm2cpio "$core" |cpio --quiet -i --to-stdout \
    "./usr/lib/senemos/kernel-updates/$release/shared-signing-input/unified-boot-manifest.json" >linked.json
jq -e --slurpfile r modules/android-ramdisk.json --arg child "$child_sha" '
    .android_bootstrap as $a | $a.profile_id=="penguin-uke-senemos" and
    $a.vbmeta_system_sha256==$child and $a.payload_sha256==$r[0].payload_sha256 and
    $a.module_ramdisk_sha256==$r[0].module_ramdisk_sha256 and
    $a.module_certificate_sha256==$r[0].module_certificate_sha256 and
    $a.module_inventory_sha256==$r[0].module_inventory_sha256' linked.json >/dev/null
for p in system_dlkm vendor_dlkm;do
    penguin_dlkm_footer "$p" "modules/$p.img"
    total=$((total+$(stat -c%s "$p.img")))
    (( total<=8317304832 ))
    mv "$p.img" result/
done
[[ $(digest "$core") == "$7" ]]
jq -n --arg release "$release" --arg core "$7" --arg input "$4" --arg vendor "$2" \
    --arg child "$child_sha" --argjson total "$total" --slurpfile link linked.json '
    {schema_version:1,role:"penguin-shared-logical",release_id:$release,core_sha256:$core,
     input_sha256:$input,vendor_receipt_sha256:$vendor,vbmeta_system_sha256:$child,
     logical_bytes:$total,boot_sha256:$link[0].boot.boot_sha256,
     storage_admission:$link[0].android_bootstrap.storage_admission}' >result/shared.json
(cd result;sha256sum *.img shared.json >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
