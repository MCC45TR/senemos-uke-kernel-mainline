#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only replay of the prelink and selector installation steps. No boot output.
set -Eeuo pipefail
export LC_ALL=C
umask 077
qemu=$(realpath -e "${SENEMOS_QEMU:?Set the verified ARM64 user emulator}")
[[ -x $qemu && $(sha256sum <"$qemu" | cut -d' ' -f1) == "${SENEMOS_QEMU_SHA256:?Missing emulator pin}" ]]
[[ $# == 14 ]] || {
    echo "Usage: $0 REPORT REPORT_SHA RECIPE LOCK_SHA LINUX_TREE RPMDB CORE_RPM GEN_INIT_CPIO INSPECTOR ADAPTER PRODUCT_OUT FSTAB CHILD CHILD_SHA" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../.." && pwd)
android=$repo/boot/initramfs/android
report=$(realpath -e "$1")
recipe=$(realpath -e "$3")
tree=$(realpath -e "$5")
db=$(realpath -e "$6")
rpm=$(realpath -e "$7")
gen=$(realpath -e "$8")
inspector=$(realpath -e "$9")
adapter=$(realpath -e "${10}")
product=$(realpath -e "${11}")
fstab=$(realpath -e "${12}")
child=$(realpath -e "${13}")
pin=${14}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" | cut -d' ' -f1; }
[[ $(digest "$report/SHA256SUMS") == "$2" && $(digest "$recipe/lock.json") == "$4" ]]
(cd "$report";sha256sum --strict --quiet -c SHA256SUMS)
(cd "$recipe";jq -r '.source_assets[] | .sha256+"  "+.path' lock.json | sha256sum --strict --quiet -c -)
receipt=$report/android-ramdisk.json
release=$(jq -er 'select(.profile_id=="penguin-uke-senemos" and .device=="uke" and
    .android_api==37 and .metadata_encryption=="wrappedkey_v0" and
    (.evidence_class=="inspection" or .evidence_class=="core-payload")) | .release_id' "$receipt")
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ ]]
[[ $(df -B1 --output=avail .|tail -1) -gt 3221225472 && $(stat -c%s "$rpm") -le 1073741824 ]]
cp --reflink=auto "$rpm" core.rpm
[[ $(digest core.rpm) == "$(jq -er .core_rpm_sha256 "$receipt")" ]]
rpmkeys --dbpath "$db" --checksig -v core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
core=$work/root
mkdir "$core"
updates=usr/lib/senemos/kernel-updates/$release
(cd "$core"
 rpm2cpio ../core.rpm |cpio -id --quiet --no-absolute-filenames \
    "./usr/lib/modules/$release/kernel/*" "./usr/lib/modules/$release/config" \
    "./usr/lib/modules/$release/modules.*" "./usr/share/senemos/uke/$release/module-signing.x509" \
    "./$updates/modules.sha256" "./$updates/linux.img" "./$updates/shared-signing-input/*")
linked=$core/$updates/shared-signing-input/unified-boot-manifest.json
jq -e --slurpfile report "$receipt" --arg boot "$(digest "$core/$updates/linux.img")" '
    .boot_profile=="systemd-shared-v1" and .boot.boot_sha256==$boot and
    .release_id==$report[0].release_id and .config_sha256==$report[0].kernel_config_sha256 and
    .module_certificate_sha256==$report[0].module_certificate_sha256 and
    .module_inventory_sha256==$report[0].module_inventory_sha256 and
    [.payloads[] | select(.target_os=="android").profile_id]==[.android_bootstrap.profile_id]
' "$linked" >/dev/null
echo "Packaged boot profile is $(jq -er .android_bootstrap.profile_id "$linked")"
modules=$core/usr/lib/modules/$release
inventory=$core/usr/lib/senemos/kernel-updates/$release/modules.sha256
cert=$core/usr/share/senemos/uke/$release/module-signing.x509
[[ $(digest "$modules/config") == "$(jq -er .kernel_config_sha256 "$receipt")" ]]
# Only replay a signed child over these three real PenguinOS framework images.
[[ $(stat -c%s "$child") -le 8192 && $pin =~ ^[0-9a-f]{64}$ ]]
cp "$child" vbmeta_system.img
[[ $(digest vbmeta_system.img) == "$pin" ]]
avbtool info_image --image vbmeta_system.img >info
grep -Eq '^Algorithm: +SHA256_RSA(2048|4096)$' info
awk '/Flags:/ {if ($NF!="0") exit 1; flags++}
     /descriptor:/ && !/Hashtree descriptor:|Prop:/ {exit 1}
     /Hash Algorithm:/ {if ($NF!="sha256") exit 1; hashes++}
     END {if(flags!=4 || hashes!=3) exit 1}' info
awk '/Partition Name:/ {print $NF}' info |sort |cmp - <(printf '%s\n' product system system_ext)
for part in product system system_ext;do
    [[ -f $product/$part.img && ! -L $product/$part.img ]]
    ln -s "$product/$part.img" "$part.img"
done
avbtool verify_image --image vbmeta_system.img
# Rebuild independently from the same signed module inventory used before link.
bash "$android/prepare-first-stage-modules.sh" --wrapped-keys "$tree" \
    "$recipe/tests/kernel-module-signatures-contract.sh" "$modules" "$inventory" "$cert" \
    "$receipt" "$android/uke-android17.modules" staged
cmp staged/ramdisk.sha256 "$report/ramdisk.sha256"
cmp staged/modules.sha256 "$report/modules.sha256"
cp "$product/ramdisk/init" init
[[ $(digest init) == "$(jq -er .init_sha256 "$receipt")" ]]
{
    for dir in dev proc sys run tmp mnt metadata debug_ramdisk second_stage_resources first_stage_ramdisk;do
        echo "dir /$dir 0755 0 0"
    done
    echo 'file /init init 0750 0 0'
} >generic.list
"$gen" -t 0 generic.list |gzip -n >generic.gz
bash "$android/assemble-first-stage.sh" "$gen" "$inspector" generic.gz "$(digest generic.gz)" \
    "$fstab" "$(jq -er .fstab_sha256 "$receipt")" staged "$release" rebuilt
payload=rebuilt/first-stage.cpio.gz
[[ $(digest "$payload") == "$(jq -er .payload_sha256 "$receipt")" ]]
printf 'uke-android-first-stage 1\n%s\n%s %s %s\n%s %s\n' "$release" \
    "$(stat -c%s "$payload")" "$(jq -er .archive_bytes "$receipt")" "$(digest "$payload")" \
    "$(stat -c%s vbmeta_system.img)" "$pin" >manifest
"$inspector" --verify-dualboot-android manifest "$payload" vbmeta_system.img
# Only the offline fstab check was performed. Preserve the report's
# evidence class and any missing kernel settings in this temporary replay.
jq '. + {storage_admission:"uke-separate-fedora-v1",persist_block_readonly:true}' \
    "$receipt" >rebuilt/android-ramdisk.json
bash "$android/stage-systemd-first-stage.sh" --prelink "$adapter" "$inspector" \
    rebuilt vbmeta_system.img "$pin" "$release" fragment
cmp manifest fragment/usr/lib/uke-shared-android/manifest
install_fragment() {
    bash "$recipe/src/boot/boot-selector/install-android-fragment.sh" fragment "$1" "$2" "$work/$3" "$tree" "$cert"
}
mkdir initrd refused
fragment_pin=$(digest fragment/SHA256SUMS)
install_fragment "$fragment_pin" "$release" initrd
(cd initrd;sha256sum --strict --quiet -c ../fragment/SHA256SUMS)
cmp "$adapter" initrd/usr/libexec/uke-android-first-stage
cmp "$payload" initrd/usr/lib/uke-shared-android/first-stage.cpio.gz
installed=initrd/usr/lib/uke-shared-android
verify=("$qemu" initrd/usr/libexec/uke-android-first-stage --verify-dualboot-android
        "$installed/manifest" "$installed/first-stage.cpio.gz")
"${verify[@]}" vbmeta_system.img
if install_fragment "$fragment_pin" "7.3.0-999-unstable" refused;then exit 1;fi
if install_fragment "$(printf '%064d' 0)" "$release" refused;then exit 1;fi
[[ -z $(find refused -mindepth 1 -print -quit) ]]
cp vbmeta_system.img changed
chmod u+w changed
# Keep the header, magic and file size intact. Change one authentication byte.
offset=256
value=$(od -An -tu1 -j "$offset" -N1 changed)
printf '%b' "$(printf '\\%03o' "$((value ^ 1))")" |
    dd of=changed bs=1 seek="$offset" conv=notrunc status=none
if "$inspector" --verify-dualboot-android manifest "$payload" changed 2>error;then exit 1;fi
grep -Fq 'vbmeta_system does not match' error
if "${verify[@]}" changed 2>arm-error;then exit 1;fi
grep -Fq 'vbmeta_system does not match' arm-error
echo "PASS $release ARM64 handoff replay, signed child, three framework images, module signatures and mismatch controls"
