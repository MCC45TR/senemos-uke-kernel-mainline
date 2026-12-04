#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Package the final linked ARM64 Image with its embedded unified payload.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 5 ]] || {
    echo "Usage: ${0##*/} BOOT_IMAGE_TOOL PREPARED_LINUX_TREE BUILD_OUTPUT COMPOSED_INITRAMFS NEW_OUTPUT_DIRECTORY" >&2
    exit 2
}

repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
packer=$(realpath -e -- "$1")
tree=$(realpath -e -- "$2")
build=$(realpath -e -- "$3")
compose=$(realpath -e -- "$4")
output=$(realpath -m -- "$5")
image=$build/arch/arm64/boot/Image
record=$compose/unified-boot-manifest.json
ramdisk=$compose/unified-initramfs.cpio.gz
[[ -x $packer && -f $image && -f $ramdisk && -f $record ]]
[[ ! -e $output && ! -L $output ]]
[[ $(stat -c %s -- "$image") -le 96464896 ]]

work=$(mktemp -d "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
bash "$tree/scripts/extract-ikconfig" "$image" > "$work/config"
cmdline=$(grep '^CONFIG_CMDLINE=' "$work/config")
pattern='^CONFIG_CMDLINE="rdinit=/init senemos\.boot=unified-v1( [A-Za-z0-9_,./:= -]+)?"$'
[[ $cmdline =~ $pattern ]] || { echo 'The embedded command line is not a unified profile' >&2; exit 1; }
read -ra arguments <<<"${BASH_REMATCH[1]}"
for argument in "${arguments[@]}"; do
    case $argument in
        root=*|rootfstype=*|rootflags=*|rdinit=*|resume=*|resume_offset=*|androidboot.*|senemos.*)
            echo "Unexpected root or boot metadata in the embedded command line: $argument" >&2
            exit 1;;
    esac
done
for flag in ARM64_4K_PAGES CMDLINE_FORCE BOOT_CONFIG BOOT_CONFIG_FORCE INITRAMFS_FORCE MODULE_SIG_FORCE; do
    grep -Fxq -- "CONFIG_$flag=y" "$work/config"
done
release=$(<"$build/include/config/kernel.release")
expected=$(jq -er --arg release "$release" '
    select(.schema_version == 1 and .release_id == $release and .architecture == "aarch64")
    | select([.payloads[].target_os] == ["linux", "android"] and .payloads[0].profile_id == "linux")
    | select(all(.payloads[];
        (.compressed_bytes == (.compressed_bytes | floor) and .compressed_bytes > 0 and .compressed_bytes <= 67108864)
        and (.archive_bytes == (.archive_bytes | floor) and .archive_bytes > 0 and .archive_bytes <= 134217728)
        and (.sha256 | test("^[0-9a-f]{64}$"))
        and (.profile_id | test("^[a-z0-9_-][a-z0-9._-]{0,62}$"))))
    | .initramfs_sha256 | select(test("^[0-9a-f]{64}$"))
' "$record")
printf '%s  %s\n' "$expected" "$ramdisk" | sha256sum -c --strict --quiet
bootstrap=$(jq -er '.payloads[1].profile_id' "$record")
if [[ $bootstrap == axionos-2.9-20261123-uke ]]; then
    usb_lock=$repo/boot/initramfs/android/axion-uke-20261123.json
    if ! grep -Fxq 'CONFIG_DM_VERITY_FEC=y' "$work/config"; then
        echo 'AxionOS Uke hashtrees require dm-verity FEC in the shared kernel' >&2
        exit 1
    fi
    if ! grep -Fxq 'CONFIG_DM_SNAPSHOT=m' "$work/config"; then
        echo 'AxionOS Uke Virtual A/B requires the signed dm-snapshot module' >&2
        exit 1
    fi
    if ! grep -Fxq 'CONFIG_DM_DEFAULT_KEY=m' "$work/config"; then
        echo 'AxionOS Uke metadata encryption requires the signed dm-default-key module' >&2
        exit 1
    fi
    if ! grep -Fxq 'CONFIG_QCOMTEE=m' "$work/config"; then
        echo 'AxionOS Uke signed early modules require the modular Qualcomm TEE driver' >&2
        exit 1
    fi
    for flag in FAT_FS VFAT_FS USB_DWC3 USB_DWC3_QCOM USB_CONFIGFS TYPEC_UCSI UCSI_PMIC_GLINK; do
        grep -Fxq "CONFIG_$flag=m" "$work/config"
    done
    for flag in NLS_CODEPAGE_437 NLS_ISO8859_1 USB_DWC3_DUAL_ROLE USB_CONFIGFS_F_FS USB_ROLE_SWITCH; do
        grep -Fxq "CONFIG_$flag=y" "$work/config"
    done
    grep -Fxq 'CONFIG_ZRAM=m' "$work/config"
    grep -Fxq 'CONFIG_ZSMALLOC=y' "$work/config"
fi

mkdir -- "$work/product"
boot=$work/product/senemos-uke-unified.boot.img
"$packer" create-bootloader-compat "$image" "$boot"
"$packer" inspect "$boot" | jq -e '
    .header_version == 4 and .page_size == 4096 and .image_bytes == 100663296 and
    .ramdisk_bytes == 0 and .signature_bytes == 0 and .os_version_encoded == 570425768 and
    (.avb_footer_present | not)
' > /dev/null
[[ $(dd if="$boot" bs=1 skip=44 count=1536 status=none | tr -d '\000' | wc -c) == 0 ]]
bash "$repo/tools/build/inspect-embedded-initramfs.sh" "$boot" "$build/System.map" "$work/readback"
cmp -- "$ramdisk" "$work/readback/initramfs.cpio.gz"
gzip -dc "$work/readback/initramfs.cpio.gz" | cpio -i --quiet --to-stdout .uke-dispatch/manifest \
    > "$work/embedded-manifest"
jq -r '"uke-unified-payloads 1", .release_id,
    (.payloads[] | [.target_os,.profile_id,.compressed_bytes,.archive_bytes,.sha256] | join(" "))' \
    "$record" | cmp - "$work/embedded-manifest"
for target in linux android; do
    read -r size payload_sha < <(jq -r --arg target "$target" '
        .payloads[] | select(.target_os == $target) | [.compressed_bytes, .sha256] | @tsv
    ' "$record")
    gzip -dc "$work/readback/initramfs.cpio.gz" |
        cpio -i --quiet --to-stdout ".uke-dispatch/$target.cpio.gz" |
        head -c "$((size + 1))" > "$work/payload"
    [[ $(stat -c %s -- "$work/payload") == "$size" ]]
    printf '%s  %s\n' "$payload_sha" "$work/payload" | sha256sum -c --strict --quiet
    if [[ $target == android && $bootstrap == axionos-2.9-20261123-uke ]]; then
        gzip -dc -- "$work/payload" | cpio -it --quiet > "$work/android-inventory"
        grep -Fxq "lib/modules/$release/kernel/drivers/md/dm-snapshot.ko" "$work/android-inventory"
        grep -Fxq "lib/modules/$release/kernel/drivers/md/dm-default-key.ko" "$work/android-inventory"
        grep -Fxq "lib/modules/$release/kernel/drivers/tee/qcomtee/qcomtee.ko" "$work/android-inventory"
        gzip -dc -- "$work/payload" | cpio -i --quiet --to-stdout "lib/modules/$release/modules.load" \
            > "$work/android-module-load"
        jq -er '.firmware_filesystem_modules[], .usb.early_modules[], .memory_modules[]' "$usb_lock" > "$work/required-modules"
        while IFS= read -r module; do
            grep -Fxq "lib/modules/$release/${module%.zst}" "$work/android-inventory"
            grep -Fxq "${module%.zst}" "$work/android-module-load"
        done < "$work/required-modules"
    fi
done
gzip -dc "$work/readback/initramfs.cpio.gz" | cpio -i --quiet --to-stdout init > "$work/dispatcher"
elf=$(readelf -hW "$work/dispatcher")
grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' <<< "$elf"
grep -Eq '^[[:space:]]*Data:.*little endian' <<< "$elf"
headers=$(readelf -lW "$work/dispatcher")
dynamic=$(readelf -dW "$work/dispatcher")
[[ $headers == *LOAD* && $headers != *INTERP* && $dynamic != *NEEDED* ]]
dispatcher_sha=$(sha256sum < "$work/dispatcher")
image_sha=$(sha256sum < "$image")
[[ $(jq -er '.kernel_sha256' "$work/readback/receipt.json") == "${image_sha%% *}" ]]

test -s "$build/modules.sha256"
modules_sha=$(sha256sum < "$build/modules.sha256")
openssl x509 -inform DER -in "$build/module-signing.x509" -noout
certificate_sha=$(sha256sum < "$build/module-signing.x509")
config_sha=$(sha256sum < "$work/config")
jq --slurpfile boot "$work/readback/receipt.json" \
    --arg module_inventory_sha256 "${modules_sha%% *}" \
    --arg module_certificate_sha256 "${certificate_sha%% *}" \
    --arg dispatcher_sha256 "${dispatcher_sha%% *}" \
    --arg config_sha256 "${config_sha%% *}" '
        . + {boot: $boot[0], module_inventory_sha256: $module_inventory_sha256,
             module_certificate_sha256: $module_certificate_sha256, config_sha256: $config_sha256,
             dispatcher_sha256: $dispatcher_sha256}
    ' "$record" > "$work/product/unified-boot-manifest.json"
(
    cd -- "$work/product"
    sha256sum senemos-uke-unified.boot.img unified-boot-manifest.json > SHA256SUMS
)
mv -T --no-clobber -- "$work/product" "$output"
test ! -e "$work/product"
