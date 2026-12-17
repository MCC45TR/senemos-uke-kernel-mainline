#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Reconstruct ABL auxiliary images from the exact embedded Android
# payload. No new boot header, signing key, device commands or slot choice.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 10 && $EUID != 0 && $3 =~ ^[a-f0-9]{64}$ && $5 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 RPMDB CORE CORE_SHA INPUTS INPUT_SHA GEN_INIT_CPIO BOARD_DIR DTBO GEOMETRY NEW_DIR" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
repo=$(realpath -e "$here/../../..")
source "$here/v4-components.sh"
source "$here/boot-version.sh"
db=$(realpath -e "$1")
core=$(realpath -e "$2")
inputs=$(realpath -e "$4")
gen=$(realpath -e "$6")
board=$(realpath -e "$7")
dtbo=$(realpath -e "$8")
geometry=$(realpath -e "$9")
out=$(realpath -m "${10}")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export TMPDIR=$work
(( $(df -B1 --output=avail .|tail -1)>6*1024*1024*1024 ))
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
jq -es 'length==1 and .[0].product=="uke" and (.[0].partitions |
    all(.boot_a,.boot_b,.vendor_boot_a,.vendor_boot_b; .==100663296) and
    all(.init_boot_a,.init_boot_b; .==8388608) and all(.dtbo_a,.dtbo_b; .==25165824))' "$geometry" >/dev/null
mkdir result board root
cp "$board"/{dtb,bootconfig} board/
cp "$dtbo" result/dtbo.img
[[ $(digest result/dtbo.img) == 74958f51ed384f86e542fefe42c2252c4f309339df5c0850287e983db89fcfda ]]
cp --reflink=auto "$core" core.rpm
bash "$repo/tests/boot-dispatch/android17-penguin-linked.sh" "$db" core.rpm "$3" "$inputs" "$5"
release=$(rpm -qp --qf '%{VERSION}-%{RELEASE}' core.rpm 2>/dev/null)
release=${release%%.fc*}-unstable
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ ]]
base=usr/lib/senemos/kernel-updates/$release
rpm2cpio core.rpm |cpio -id --quiet --no-absolute-filenames "./$base/linux.img" \
    "./$base/shared-signing-input/*" "./usr/lib/modules/$release/System.map"
bundle=$base/shared-signing-input
cp "$bundle/unified-boot-manifest.json" result/boot.json
cp --reflink=auto "$base/linux.img" result/boot.img
for opt in INITRAMFS_FORCE CMDLINE_FORCE QCOM_UKE_ABL_DT BOOT_CONFIG BOOT_CONFIG_FORCE;do
    grep -Fxq "CONFIG_$opt=y" "$bundle/.config"
done
grep -Eq '^CONFIG_CMDLINE=".* senemos.boot=shared-v1"$' "$bundle/.config"
bash "$repo/tools/build/inspect-embedded-initramfs.sh" result/boot.img "usr/lib/modules/$release/System.map" embedded
gzip -dc embedded/initramfs.cpio.gz |cpio -i --quiet --to-stdout usr/lib/uke-shared-android/first-stage.cpio.gz >payload.gz
jq -e --slurpfile boot embedded/receipt.json --arg payload "$(digest payload.gz)" --arg pin "$5" '
    .boot==$boot[0] and .proof_only==true and .boot_profile=="systemd-shared-v1" and
    .android_bootstrap.profile_id=="penguin-uke-senemos" and
    .android_bootstrap.input_manifest_sha256==$pin and
    .android_bootstrap.storage_admission=="uke-separate-fedora-v1" and
    .android_bootstrap.payload_sha256==$payload' result/boot.json >/dev/null
unpack_bootimg --boot_img result/boot.img --out boot >header
grep -Fxq 'boot image header version: 4' header
grep -Fxq 'os version: 17.0.0' header
grep -Fxq 'os patch level: 2026-08' header
[[ ! -s boot/ramdisk && $(stat -c%s result/boot.img) == 100663296 ]]
# The linked-image verifier above validated the archive. Limit the re-pack
# to the exact PenguinOS path set, with no symlinks or additional executables.
gzip -dc payload.gz >payload
(cd root;cpio -id --quiet --no-absolute-filenames <../payload)
[[ -z $(find root ! -type f ! -type d -print -quit) ]]
cmp root/init "$inputs/init"
cmp root/first_stage_ramdisk/fstab.qcom "$inputs/fstab.qcom"
prefix=lib/modules/$release
bash "$here/early-modules.sh" shared >load
cmp "root/$prefix/modules.load" load
{
    echo first_stage_ramdisk/fstab.qcom
    echo init
    { cat load;printf '%s\n' modules.{alias,blocklist,dep,load,options,softdep}; }|sed "s|^|$prefix/|"
} |sort >expected
find root -type f -printf '%P\n'|sort|cmp - expected
echo 'file /init root/init 0750 0 0' >generic.list
{
    for dir in dev proc sys run tmp mnt metadata debug_ramdisk second_stage_resources first_stage_ramdisk;do
        echo "dir /$dir 0755 0 0"
    done
    awk -F/ '$1=="lib"{p="lib";print p;for(i=2;i<NF;i++){p=p "/" $i;print p}}' expected |
        sort -u |awk '{ print "dir /" $0 " 0755 0 0" }'
    awk '$0!="init"{ print "file /" $0 " root/" $0 " 0644 0 0" }' expected
} >platform.list
for p in generic platform;do "$gen" -t 0 "$p.list"|gzip -n -9 >"$p.gz";done
penguin_v4_auxiliaries generic.gz platform.gz board result
for p in init_boot vendor_boot;do
    unpack_bootimg --boot_img "result/$p.img" --out "$p" >"$p.header"
    grep -Eq 'boot image header version: 4$' "$p.header"
done
cmp init_boot/ramdisk generic.gz
cmp vendor_boot/vendor_ramdisk00 platform.gz
cmp vendor_boot/dtb board/dtb
cmp vendor_boot/bootconfig board/bootconfig
mkdir readback
for file in vendor_boot/vendor_ramdisk00 init_boot/ramdisk;do
    gzip -dc "$file" |(cd readback;cpio -id --quiet --no-absolute-filenames)
done
diff -qr root readback
# Hash the entire signed RPM boot including its padding, without appending
# a footer. Only the detached descriptor uses dynamic size calculation.
cd result
sha256sum boot.img init_boot.img vendor_boot.img dtbo.img >inputs.sha256
descriptors=()
for part in boot init_boot vendor_boot dtbo;do
    before=$(digest "$part.img")
    salt=$(printf 'uke/penguin/shared-v4/%s/%s' "$part" "$before"|sha256sum|cut -d' ' -f1)
    if [[ $part == boot ]];then
        size=(--dynamic_partition_size)
    else
        size=(--partition_size "$(jq -er --arg p "$part" '.partitions[$p+"_a"]' "$geometry")")
    fi
    props=()
    if [[ $part != dtbo ]];then props+=(--prop "com.android.build.$part.os_version:17");fi
    if [[ $part == boot ]];then props+=(--prop "com.android.build.boot.security_patch:$penguin_boot_patch");fi
    avbtool add_hash_footer --image "$part.img" --partition_name "$part" "${size[@]}" \
        --hash_algorithm sha256 --salt "$salt" "${props[@]}" --do_not_append_vbmeta_image \
        --output_vbmeta_image "../$part.descriptor"
    descriptors+=(--include_descriptors_from_image "../$part.descriptor")
done
sha256sum --strict --quiet -c inputs.sha256
avbtool make_vbmeta_image "${descriptors[@]}" --flags 0 --output boot-descriptors.img
avbtool verify_image --image boot-descriptors.img
avbtool info_image --image boot-descriptors.img >../info
penguin_check_boot_properties ../info boot
awk '/Hash descriptor:/{count++} /Flags:/{if($NF!=0)exit 1}
     /Image Size:/{size=$3} /Partition Name:/ && $NF=="boot" && size==100663296{full++}
     END{if(count!=4 || full!=1)exit 1}' ../info
awk '/Partition Name:/ {print $NF}' ../info|sort|cmp - <(printf '%s\n' boot dtbo init_boot vendor_boot)
jq -n --arg core "$3" --arg geometry "$(digest "$geometry")" --arg release "$release" \
    --arg payload "$(digest ../payload.gz)" --arg patch "$penguin_boot_patch" '
    {schema_version:1,role:"penguin-shared-v4",core_sha256:$core,release_id:$release,
     geometry_sha256:$geometry,embedded_payload_sha256:$payload,compatibility_header_month:"2026-08",
     primary_boot_patch:$patch,proof_only:true,root_signed:false,flash_targets:[]}' >shared-v4.json
sha256sum *.img *.json inputs.sha256 >SHA256SUMS
cd ..
mv -nT result "$out"
[[ ! -e result ]]
echo 'PASS shared v4 readback and four detached hashes. No root signature or installation.'
