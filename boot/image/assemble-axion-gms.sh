#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare system, vendor and ODM inputs for the root AVB producer. PINS_JSON
# is an independently reviewed build record. This output cannot be flashed.
set -Eeuo pipefail
export LC_ALL=C
umask 077
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 9 ]] || {
    echo "Usage: $0 PINS_JSON TRUST_DB BOOT_CODEC AVBTOOL CORE_RPM SIGNED_SRPM SYSTEM_PRELINK LOGICAL_GMS NEW_DIR" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(realpath -e -- "$here/../..")
[[ ! -e $9 && ! -L $9 ]]
out=$(realpath -m -- "$9")
trust=$(realpath -e -- "$2")
codec=$(realpath -e -- "$3")
avb=$(realpath -e -- "$4")
core=$(realpath -e -- "$5")
srpm=$(realpath -e -- "$6")
pre=$(realpath -e -- "$7")
logical=$(realpath -e -- "$8")
work=$(mktemp -d -- "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
copy() {
    [[ -f $1 && ! -L $1 && $(stat -c %s "$1") -le $3 ]]
    cp --reflink=auto -- "$1" "$2"
    [[ -f $2 && ! -L $2 && $(stat -c %s "$2") -le $3 ]]
}
copy "$1" "$work/pins" 16384
cd "$work"
pin() { jq -ser --arg k "$1" 'select(length==1) | .[0][$k] | select(type=="string" and test("^[a-f0-9]{64}$") and (test("^0+$")|not))' pins; }
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
copy "$pre/system-prelink.json" prelink 32768
copy "$logical/logical-images.json" vendor 65536
[[ $(digest prelink) == "$(pin system_prelink_sha256)" && $(digest vendor) == "$(pin logical_images_sha256)" ]]
mkdir -p result/logical
bash "$repo/tools/build/verify-common-image.sh" --export-shared "$trust" "$codec" "$core" "$srpm" \
    "$(pin core_sha256)" "$(pin srpm_sha256)" result/proof > result/image.json
proof=result/proof
json=$proof/unified-boot-manifest.json
jq -en --slurpfile pins pins --slurpfile image result/image.json --slurpfile manifest "$json" \
    --slurpfile system prelink --slurpfile vendor vendor -f "$here/axion-gms-pair.jq" > result/logical/logical-images.json
archive=uke-shared-axion-20261208-gms-inputs.tar.xz
rpm2cpio "$srpm" | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner "*$archive"
[[ -f $archive && ! -L $archive && $(digest "$archive") == "$(pin source644_sha256)" ]]
mkdir stock
tar -xJf "$archive" -C stock --no-same-owner --no-same-permissions \
    init_boot.img fstab.qcom vbmeta_system.img vbmeta_system.signed.img
root=$(jq -er '.images["system.img"].verity_root_digest' prelink)
bash "$repo/packaging/rpm/kernel/prepare-axion-inputs.sh" stock stock/vbmeta_system.signed.img \
    "$(pin vbmeta_system_sha256)" "$(pin avbpubkey_sha256)" "$root" replay
cmp "$archive" "replay/$archive"
cp stock/vbmeta_system.signed.img result/vbmeta_system.img
bash "$repo/tools/build/inspect-embedded-initramfs.sh" "$proof/senemos-uke-unified.boot.img" --receipt "$json" boot
for name in manifest first-stage.cpio.gz; do
    gzip -dc boot/initramfs.cpio.gz | cpio -i --quiet --to-stdout "usr/lib/uke-shared-android/$name" > "$name"
done
jq -e .android_bootstrap "$json" > android
release=$(jq -er .release_id "$json")
printf 'uke-android-first-stage 1\n%s\n%s %s %s\n4096 %s\n' "$release" \
    "$(stat -c %s first-stage.cpio.gz)" "$(jq -er .archive_bytes android)" \
    "$(digest first-stage.cpio.gz)" "$(digest result/vbmeta_system.img)" | cmp - manifest
bash "$repo/packaging/rpm/kernel/axion-gms/first-stage-header.sh" \
    "$repo/kernel/patches/boot/uke-axion-memory-738/axion-uke-20261208-gms.json" android first-stage.cpio.gz "$release" > header
for part in system vendor odm; do
    path=$logical
    if [[ $part == system ]]; then path=$pre; fi
    target=result/logical/$part.img
    copy "$path/$part.img" "$target" 2147483648
    [[ $(digest "$target") == "$(jq -er --arg part "$part.img" '.images[$part].sha256' result/logical/logical-images.json)" ]]
    e2fsck -fn "$target" > "$part.fsck" 2>&1
    if [[ $part == system ]]; then
        bash "$here/prepare-axion-child-descriptor.sh" "$avb" stock/vbmeta_system.img "$target" "$root" system.vbmeta
    else
        "$avb" verify_image --image "$target" > "$part.verity"
        "$avb" info_image --image "$target" > "$part.info"
        tree=$(jq -er --arg part "$part.img" '.images[$part].verity_root_digest' vendor)
        grep -Eq "^ +Root Digest: +$tree$" "$part.info"
        grep -Eq "^ +Partition Name: +$part$" "$part.info"
    fi
done
dump() {
    debugfs -R "dump /$2 $3" "result/logical/$1.img" 2>>debugfs.log
    [[ -s $3 && ! -L $3 ]]
}
dump system system/bin/init init
dump vendor bin/vendor_modprobe.sh helper
dump vendor build.prop props
dump vendor etc/fstab.qcom fstab
cmp helper "$proof/axion-boot-modules"
[[ $(digest init) == "$(jq -er .init_rpm.init_sha256 prelink)" &&
   $(digest props) == "$(jq -er .metadata_key_init.vendor_build_prop_sha256 vendor)" &&
   $(digest fstab) == "$(jq -er .persist_mount.fstab_sha256 vendor)" ]]
if grep -aFq oplusboot.verifiedbootstate init; then exit 1; fi
awk '/^[[:space:]]*ro[.]crypto[.]metadata_init_delete_all_keys[.]enabled[[:space:]]*=/ {
    if ($0!="ro.crypto.metadata_init_delete_all_keys.enabled=false") exit 1; n++
} END {if (n!=1) exit 1}' props
awk '$1=="/dev/block/bootdevice/by-name/persist" || $2=="/mnt/vendor/persist" {
    if ($1!="/dev/block/bootdevice/by-name/persist" || $2!="/mnt/vendor/persist" || $3!="ext4" ||
        $4!="ro,noload,noatime,nosuid,nodev,barrier=1" || $5!="wait" || NF!=5) exit 1; n++
} END {if (n!=1) exit 1}' fstab
(cd result/logical; sha256sum vendor.img odm.img system.img logical-images.json > SHA256SUMS)
jq -n --slurpfile i result/image.json --slurpfile p pins --arg logical "$(digest result/logical/logical-images.json)" \
    --arg manifest "$(digest "$json")" '{scope:"system-vendor-odm-only",root_avb_signed:false,
        pins:$p[0],image:$i[0],unified_manifest_sha256:$manifest,logical_images_sha256:$logical}' > result/pair.json
(cd result; sha256sum proof/SHA256SUMS logical/SHA256SUMS image.json vbmeta_system.img pair.json > SHA256SUMS)
mv -T --no-clobber result "$out"
[[ ! -e result ]]
