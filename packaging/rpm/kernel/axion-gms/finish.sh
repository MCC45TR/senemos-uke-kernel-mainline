#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# AArch64 COPR worker only. Bind the vendor module verifier to the first
# stage recovered from the very same Image that Fedora boots.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && $(uname -m) == aarch64 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
shared=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
release=$3
child=$4
reference=$5
[[ $child =~ ^[a-f0-9]{64}$ && $child != "$reference" && ! $child =~ ^0+$ ]]
[[ $reference == 599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be ]]
android=$build/shared-android-build
out=$android/final
source=$shared/boot/initramfs/android
profile=$source/axion-uke-20261208-gms.json
json=$out/unified-boot-manifest.json
boot=$out/senemos-uke-unified.boot.img
check=$build/gms-preflight
work=$(mktemp -d -- "$build/.gms.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
(cd "$out" && sha256sum --check --strict --quiet SHA256SUMS)
printf '%s\n' "$release" 592aaf4e0e5663bb26f577c06272f5a13d26d1f4 | cmp - "$check/identity"
cmp "$check/modules.sha256" "$out/modules.sha256"
cmp "$build/modules.sha256" "$out/modules.sha256"
cmp "$build/linux.img" "$boot"
bash "$here/boot-receipt.sh" --verify "$android/senemos-boot.json" "$json"
openssl x509 -inform DER -in "$build/module-signing.x509" -noout
"$build/boot-image" inspect "$boot" | jq -e '
    .header_version==4 and .page_size==4096 and .image_bytes==100663296 and
    .ramdisk_bytes==0 and .signature_bytes==0 and .os_version_encoded==570425768 and
    (.avb_footer_present|not)
' >/dev/null
dd if="$boot" bs=1 skip=44 count=1536 status=none | cmp -n 1536 - /dev/zero
for flag in DM_SNAPSHOT DM_DEFAULT_KEY QCOMTEE FAT_FS VFAT_FS USB_DWC3 USB_DWC3_QCOM \
    USB_CONFIGFS TYPEC_UCSI UCSI_PMIC_GLINK ZRAM EROFS_FS FUSE_FS DMABUF_HEAPS_SYSTEM; do
    grep -Fxq "CONFIG_$flag=m" "$out/.config"
done
for flag in DM_VERITY_FEC NLS_CODEPAGE_437 NLS_ISO8859_1 USB_DWC3_DUAL_ROLE \
    USB_CONFIGFS_F_FS USB_ROLE_SWITCH ZSMALLOC MODULE_SIG_FORCE; do
    grep -Fxq "CONFIG_$flag=y" "$out/.config"
done
jq -e --arg child "$child" --arg reference "$reference" --arg release "$release" \
    --arg src "$(<"$shared/source-commit")" --arg config "$(digest "$out/.config")" \
    --arg inventory "$(digest "$out/modules.sha256")" --arg cert "$(digest "$build/module-signing.x509")" \
    --arg kernel "$(digest "$build/arch/arm64/boot/Image")" --arg boot "$(digest "$boot")" \
    --slurpfile a "$android/android-ramdisk.json" '
    .schema_version==1 and .proof_only==true and .release_id==$release and .proof_source_commit==$src and
    .boot_profile=="systemd-shared-v1" and .architecture=="aarch64" and
    .boot.kernel_sha256==$kernel and .boot.boot_sha256==$boot and .config_sha256==$config and
    .module_inventory_sha256==$inventory and .module_certificate_sha256==$cert and
    .payloads==[{target_os:"linux",profile_id:"linux"},{target_os:"android",profile_id:$a[0].profile_id}] and
    .android_bootstrap==$a[0] and (.android_bootstrap | .evidence_class=="prelink" and
       .vbmeta_system_sha256==$child and .reference_vbmeta_system_sha256==$reference and
       .module_inventory_sha256==$inventory and .module_certificate_sha256==$cert)
' "$json" >/dev/null
bash "$shared/tools/build/inspect-embedded-initramfs.sh" "$boot" "$build/System.map" "$work/readback"
jq -cS .boot "$json" | cmp - <(jq -cS . "$work/readback/receipt.json")
cmp "$work/readback/initramfs.cpio.gz" "$build/boot-initramfs.cpio.gz"
(cd "$android/fragment"; sha256sum --check --strict --quiet SHA256SUMS)
for path in etc/uke-shared-boot.profile usr/libexec/uke-android-first-stage \
    usr/lib/uke-shared-android/{manifest,first-stage.cpio.gz}; do
    gzip -dc "$work/readback/initramfs.cpio.gz" | cpio -i --quiet --to-stdout "$path" |
        cmp - "$android/fragment/$path"
done
payload=$android/fragment/usr/lib/uke-shared-android/first-stage.cpio.gz
printf 'uke-android-first-stage 1\n%s\n%s %s %s\n4096 %s\n' "$release" \
    "$(stat -c %s "$payload")" "$(jq -er .android_bootstrap.archive_bytes "$json")" \
    "$(digest "$payload")" "$child" | cmp - "$android/fragment/usr/lib/uke-shared-android/manifest"
bash "$here/first-stage-header.sh" "$profile" "$android/android-ramdisk.json" "$payload" "$release" \
    > "$work/axion-boot-module-set.h"
helper=$out/axion-boot-modules
[[ ! -e $helper && ! -L $helper ]]
g++ -std=c++20 -O2 -Wall -Wextra -Werror -static -s -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -I "$work" "$source/axion-boot-modules.cpp" -o "$helper"
for elf in "$helper" "$android/fragment/usr/libexec/uke-android-first-stage"; do
    readelf -hW "$elf" > "$work/elf"
    grep -Eq 'Machine: +AArch64' "$work/elf"
    grep -Eq 'Data:.*little endian' "$work/elf"
    headers=$(readelf -lW "$elf")
    dynamic=$(readelf -dW "$elf")
    [[ $headers == *LOAD* && $headers != *INTERP* && $dynamic != *NEEDED* ]]
done
strings "$helper" | grep -Fx -- '--load-native-hardware' > /dev/null
jq -e --arg helper "$(digest "$helper")" --arg fedora "$(<"$check/fedora.sha256")" '
    select($fedora|test("^[0-9a-f]{64}$")) |
    .fedora_preflight_sha256=$fedora |
    .android_bootstrap += {boot_modules_helper_sha256:$helper,native_hardware_loader:"firmware-readback-v1"}
' "$json" > "$work/final.json"
install -m644 "$work/final.json" "$json"
(cd "$out"; sha256sum senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 \
    axion-boot-modules > SHA256SUMS; sha256sum --check --strict --quiet SHA256SUMS)
