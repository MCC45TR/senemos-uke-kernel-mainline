#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare the final Senemos systemd boot for the Android AVB signer.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 ]] || {
    echo "Usage: ${0##*/} BOOT_IMAGE_TOOL LINUX_TREE BUILD_OUTPUT SHARED_ANDROID_OUTPUT" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
packer=$(realpath -e -- "$1")
tree=$(realpath -e -- "$2")
build=$(realpath -e -- "$3")
android=$(realpath -e -- "$4")
source=$(<"$repo/source-commit")
release=$(<"$build/include/config/kernel.release")
[[ $source =~ ^[a-f0-9]{40}$ && $release =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ ]]
[[ ! -e $android/final && ! -L $android/final ]]
digest() { sha256sum < "$1" | cut -d ' ' -f 1; }

work=$(mktemp -d -- "$android/.signing-input.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
image=$build/arch/arm64/boot/Image
mkdir "$work/result"
out=$work/result
bash "$tree/scripts/extract-ikconfig" "$image" > "$out/.config"
grep -Eq '^CONFIG_CMDLINE="rdinit=/usr/lib/systemd/systemd root=PARTLABEL=linux .* senemos[.]boot=shared-v1"$' "$out/.config"
for flag in ARM64_4K_PAGES CMDLINE_FORCE BOOT_CONFIG INITRAMFS_FORCE MODULE_SIG_FORCE DM_VERITY_FEC; do
    grep -Fxq "CONFIG_$flag=y" "$out/.config"
done
for flag in DM_SNAPSHOT DM_DEFAULT_KEY QCOMTEE; do grep -Fxq "CONFIG_$flag=m" "$out/.config"; done
install -m644 "$build/modules.sha256" "$out/modules.sha256"

boot=$out/senemos-uke-unified.boot.img
"$packer" create-bootloader-compat "$image" "$boot"
"$packer" extract "$boot" "$work/Image.readback"
cmp -- "$image" "$work/Image.readback"
bash "$repo/tools/build/inspect-embedded-initramfs.sh" "$boot" "$build/System.map" "$work/cpio"
cmp -- "$build/boot-initramfs.cpio.gz" "$work/cpio/initramfs.cpio.gz"
gzip -dc "$work/cpio/initramfs.cpio.gz" |
    cpio -i --quiet --to-stdout usr/lib/uke-shared-android/first-stage.cpio.gz > "$work/android.cpio.gz"
cmp -- "$work/android.cpio.gz" "$android/fragment/usr/lib/uke-shared-android/first-stage.cpio.gz"

jq -en --arg release "$release" --arg source "$source" --arg config "$(digest "$out/.config")" \
    --arg modules "$(digest "$out/modules.sha256")" --arg cert "$(digest "$build/module-signing.x509")" \
    --arg payload "$(digest "$work/android.cpio.gz")" \
    --slurpfile android "$android/android-ramdisk.json" --slurpfile boot "$work/cpio/receipt.json" '
    $android[0] as $a | $boot[0] as $b |
    select($a.evidence_class=="prelink" and $a.release_id==$release and $a.payload_sha256==$payload and
           $a.module_inventory_sha256==$modules and $a.module_certificate_sha256==$cert and
           ($a.vbmeta_system_sha256 | test("^[a-f0-9]{64}$")) and
           $b.boot_bytes==100663296 and $b.external_ramdisk_bytes==0 and $b.signature_bytes==0) |
    {schema_version:1,architecture:"aarch64",release_id:$release,proof_only:true,
     boot_profile:"systemd-shared-v1",proof_source_commit:$source,
     config_sha256:$config,module_inventory_sha256:$modules,module_certificate_sha256:$cert,
     boot:$b,payloads:[{target_os:"linux",profile_id:"linux"},{target_os:"android",profile_id:$a.profile_id}],
     android_bootstrap:$a}
' > "$out/unified-boot-manifest.json"
(cd "$out"; sha256sum senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 > SHA256SUMS)
mv -T --no-clobber -- "$out" "$android/final"
[[ ! -e $out ]]
