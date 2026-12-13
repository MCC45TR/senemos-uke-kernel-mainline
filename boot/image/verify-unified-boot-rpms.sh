#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extract and verify the shared AxionOS boot image from published RPMs.
set -Eeuo pipefail
export LC_ALL=C
umask 077

if [[ $# != 4 && $# != 5 ]]; then
    printf 'Usage: %s [HISTORICAL_PROOF_RPM] CORE_RPM RPM_TRUST_DB EXPECTED_SOURCE_COMMIT NEW_OUTPUT\n' "${0##*/}" >&2
    exit 2
fi
historical=false
if [[ $# == 5 ]]; then
    historical=true
    proof_rpm=$(realpath -e -- "$1")
    shift
fi
core_rpm=$(realpath -e -- "$1")
trust=$(realpath -e -- "$2")
source=$3
output=$(realpath -m -- "$4")
rpm_files=("$core_rpm")
if [[ $historical == true ]]; then
    rpm_files+=("$proof_rpm")
else
    proof_rpm=$core_rpm
fi
[[ -f $proof_rpm && -f $core_rpm && -d $trust && $source =~ ^[a-f0-9]{40}$ ]]
[[ ! -e $output && ! -L $output ]]
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
lock=$repo/boot/initramfs/android/axion-uke-20261123.json
work=$(mktemp -d -- "${output%/*}/.verify-unified-rpms.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT

for rpm_file in "${rpm_files[@]}"; do
    rpmkeys --dbpath "$trust" --checksig --verbose "$rpm_file" > "$work/signature"
    grep -Eq 'Header OpenPGP .*signature.*: OK$' "$work/signature"
done
format='%{NAME} %{VERSION} %{RELEASE} %{ARCH}\n'
core_nevra=$(rpm -qp --dbpath "$trust" --qf "$format" "$core_rpm")
read -r core_name version rpm_release architecture <<< "$core_nevra"
package=senemos-uke-linux-kernel-mainline-unstable
[[ $core_name == "$package-core" && $architecture == aarch64 ]]
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $rpm_release =~ ^[0-9]+(\.[A-Za-z0-9_]+)*$ ]]
release=$version-${rpm_release%%.*}-unstable

if [[ $historical == true ]]; then
    proof_nevra=$(rpm -qp --dbpath "$trust" --qf "$format" "$proof_rpm")
    [[ $proof_nevra == "$package-unified-boot-proof $version $rpm_release aarch64" ]]
    proof_root=usr/share/senemos/uke-unified-proof/$release
else
    proof_root=usr/share/senemos/uke/$release/unified
fi
inventory=usr/lib/senemos/kernel-updates/$release/modules.sha256
certificate=usr/share/senemos/uke/$release/module-signing.x509
proof_files=(senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256)
proof_paths=()
for file in "${proof_files[@]}" SHA256SUMS; do proof_paths+=("./$proof_root/$file"); done
(
    cd "$work"
    rpm2cpio "$proof_rpm" | cpio -id --quiet "${proof_paths[@]}" "./$proof_root/axion-boot-modules"
    for path in "${proof_paths[@]}"; do [[ -f $path && ! -L $path ]]; done
)
proof=$work/$proof_root
boot=$proof/senemos-uke-unified.boot.img
manifest=$proof/unified-boot-manifest.json
helper_digest=$(jq -er '.android_bootstrap | if has("boot_modules_helper_sha256") then
    .boot_modules_helper_sha256 | select(test("^[a-f0-9]{64}$")) else "" end' "$manifest")
helper=$proof/axion-boot-modules
if [[ -n $helper_digest ]]; then
    [[ -f $helper && ! -L $helper && -x $helper ]]
    printf '%s  %s\n' "$helper_digest" "$helper" | sha256sum --check --strict --status
    elf=$(readelf -hW "$helper")
    grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' <<< "$elf"
    headers=$(readelf -lW "$helper")
    dynamic=$(readelf -dW "$helper")
    [[ $headers == *LOAD* && $headers != *INTERP* && $dynamic != *NEEDED* ]]
    proof_files+=(axion-boot-modules)
else
    [[ ! -e $helper && ! -L $helper ]]
fi
if jq -e '.android_bootstrap | has("native_hardware_loader")' "$manifest" >/dev/null; then
    [[ -n $helper_digest ]]
    jq -e '.android_bootstrap.native_hardware_loader == "firmware-readback-v1"' "$manifest" >/dev/null
    strings -- "$helper" | grep -Fx -- '--load-native-hardware' >/dev/null
fi
if jq -e '.android_bootstrap | has("turnip_bind_probe")' "$manifest" >/dev/null; then
    [[ -n $helper_digest ]]
    jq -e '.android_bootstrap.turnip_bind_probe == "readonly-inode-v1"' "$manifest" >/dev/null
    strings -- "$helper" | grep -Fx -- '--check-turnip-bind' >/dev/null
fi
(
    cd "$proof"
    awk '{print $2}' SHA256SUMS | sort | cmp - <(printf '%s\n' "${proof_files[@]}" | sort)
    sha256sum --check --strict SHA256SUMS
)
drivers=(
    drivers/md/dm-mod drivers/md/dm-bufio drivers/md/dm-verity
    drivers/md/dm-snapshot drivers/md/dm-default-key
    drivers/phy/qualcomm/phy-qcom-qmp-ufs drivers/soc/qcom/qcom_ice
    drivers/ufs/host/ufs-qcom drivers/tee/qcomtee/qcomtee
)
if jq -e '.android_bootstrap | has("firmware_filesystem_modules")' "$manifest" >/dev/null; then
    firmware_modules=$(jq -er '.android_bootstrap.firmware_filesystem_modules[]' "$manifest")
    [[ $firmware_modules == "$(jq -er '.firmware_filesystem_modules[]' "$lock")" ]]
    while IFS= read -r module; do
        driver=${module#kernel/}
        drivers+=("${driver%.ko.zst}")
    done <<< "$firmware_modules"
fi
usb_udc=$(jq -er '.android_bootstrap | if has("usb_udc") then .usb_udc else "" end | select(type == "string")' "$manifest")
if [[ -n $usb_udc ]]; then
    [[ $usb_udc == "$(jq -er '.usb.udc' "$lock")" ]]
    usb_modules=$(jq -er '.usb.early_modules[]' "$lock")
    while IFS= read -r module; do
        driver=${module#kernel/}
        drivers+=("${driver%.ko.zst}")
    done <<< "$usb_modules"
fi
if [[ -n $helper_digest ]]; then
    memory_modules=$(jq -er '.android_bootstrap.memory_modules[]' "$manifest")
    [[ $memory_modules == "$(jq -er '.memory_modules[]' "$lock")" ]]
    while IFS= read -r module; do
        driver=${module#kernel/}
        drivers+=("${driver%.ko.zst}")
    done <<< "$memory_modules"
    grep -Fxq 'CONFIG_ZRAM=m' "$proof/.config"
    grep -Fxq 'CONFIG_ZSMALLOC=y' "$proof/.config"
fi
core_paths=("./$inventory" "./$certificate")
for driver in "${drivers[@]}"; do core_paths+=("./usr/lib/modules/$release/kernel/$driver.ko.zst"); done
(
    cd "$work"
    rpm2cpio "$core_rpm" | cpio -id --quiet "${core_paths[@]}"
    for path in "${core_paths[@]}"; do [[ -f $path && ! -L $path ]]; done
)
cmp "$proof/modules.sha256" "$work/$inventory"
for flag in ARM64_4K_PAGES CMDLINE_FORCE BOOT_CONFIG BOOT_CONFIG_FORCE INITRAMFS_FORCE MODULE_SIG_FORCE DM_VERITY_FEC; do
    grep -Fxq "CONFIG_$flag=y" "$proof/.config"
done
for flag in DM_SNAPSHOT DM_DEFAULT_KEY QCOMTEE; do grep -Fxq "CONFIG_$flag=m" "$proof/.config"; done
if [[ $historical == false ]]; then
    grep -Fxq 'CONFIG_ANDROID_BINDER_IPC=y' "$proof/.config"
    grep -Fxq 'CONFIG_ANDROID_BINDERFS=y' "$proof/.config"
    grep -Fxq 'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' "$proof/.config"
fi
if [[ -n $usb_udc ]]; then
    for flag in USB_DWC3 USB_DWC3_QCOM USB_CONFIGFS TYPEC_UCSI UCSI_PMIC_GLINK; do
        grep -Fxq "CONFIG_$flag=m" "$proof/.config"
    done
    for flag in USB_DWC3_DUAL_ROLE USB_CONFIGFS_F_FS USB_ROLE_SWITCH; do
        grep -Fxq "CONFIG_$flag=y" "$proof/.config"
    done
fi
grep -Eq '^CONFIG_CMDLINE="rdinit=/init senemos\.boot=unified-v1([[:space:]]|")' "$proof/.config"
openssl x509 -inform DER -in "$work/$certificate" -noout
check_manifest_hash() {
    local key=$1 path=$2 hash
    hash=$(jq -er --arg key "$key" '.[$key] | select(test("^[a-f0-9]{64}$"))' "$manifest")
    printf '%s  %s\n' "$hash" "$path" | sha256sum --check --strict --status
}
check_manifest_hash config_sha256 "$proof/.config"
check_manifest_hash module_inventory_sha256 "$proof/modules.sha256"
check_manifest_hash module_certificate_sha256 "$work/$certificate"
jq -e --arg release "$release" --arg source "$source" --slurpfile lock "$lock" '
    .schema_version==1 and .architecture=="aarch64" and .release_id==$release and
    .proof_only==true and .proof_source_commit==$source and
    ([.payloads[].target_os]==["linux","android"]) and
    .payloads[0].profile_id=="linux" and .payloads[1].profile_id==$lock[0].profile_id and
    .android_bootstrap.profile_id==$lock[0].profile_id and
    .android_bootstrap.ota_sha256==$lock[0].ota_sha256 and
    .android_bootstrap.storage_admission=="uke-separate-fedora-v1" and
    .android_bootstrap.snapshot_backend==$lock[0].snapshot_backend and
    .android_bootstrap.metadata_encryption==$lock[0].metadata_encryption and
    .android_bootstrap.tee_driver==$lock[0].tee_driver and
    .boot.boot_bytes==100663296 and .boot.external_ramdisk_bytes==0 and
    .boot.signature_bytes==0 and .boot.initramfs_sha256==.initramfs_sha256
' "$manifest" >/dev/null
sh "$repo/tools/build/inspect-embedded-initramfs.sh" "$boot" --receipt "$manifest" "$work/embedded"
archive=$work/embedded/initramfs.cpio.gz

gzip -dc -- "$archive" | cpio -i --quiet --to-stdout .uke-dispatch/manifest > "$work/embedded-manifest"
jq -r '"uke-unified-payloads 1", .release_id,
    (.payloads[] | [.target_os,.profile_id,.compressed_bytes,.archive_bytes,.sha256] | join(" "))' \
    "$manifest" | cmp - "$work/embedded-manifest"
for target in linux android; do
    gzip -dc -- "$archive" | cpio -i --quiet --to-stdout ".uke-dispatch/$target.cpio.gz" > "$work/$target.cpio.gz"
    read -r bytes hash < <(jq -er --arg target "$target" '
        .payloads[] | select(.target_os==$target) | [.compressed_bytes,.sha256] | @tsv
    ' "$manifest")
    [[ $(stat -c %s "$work/$target.cpio.gz") == "$bytes" && $hash =~ ^[a-f0-9]{64}$ ]]
    printf '%s  %s\n' "$hash" "$work/$target.cpio.gz" | sha256sum --check --strict --status
done
gzip -dc -- "$archive" | cpio -i --quiet --to-stdout init > "$work/dispatcher"
check_manifest_hash dispatcher_sha256 "$work/dispatcher"
elf=$(readelf -hW "$work/dispatcher")
headers=$(readelf -lW "$work/dispatcher")
dynamic=$(readelf -dW "$work/dispatcher")
grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' <<< "$elf"
[[ $headers == *LOAD* && $headers != *INTERP* && $dynamic != *NEEDED* ]]

gzip -dc -- "$work/android.cpio.gz" > "$work/android.cpio"
if jq -e '.android_bootstrap | has("donor_fstab_sha256")' "$manifest" >/dev/null; then
    donor_fstab_hash=$(jq -er '.files["fstab.qcom"]' "$lock")
    fstab_hash=$(jq -er --arg donor "$donor_fstab_hash" '
        .android_bootstrap | select(.donor_fstab_sha256 == $donor) |
        .fstab_sha256 | select(. != $donor and test("^[a-f0-9]{64}$"))
    ' "$manifest")
    cpio -i --quiet --to-stdout first_stage_ramdisk/fstab.qcom < "$work/android.cpio" > "$work/axion-fstab"
    printf '%s  %s\n' "$fstab_hash" "$work/axion-fstab" | sha256sum --check --strict --status
    awk '
        $1 == "system" && $2 == "/system" {
            if (NF != 5 || $3 !~ /^(erofs|ext4)$/ || seen[$3]++ ||
                $5 !~ /(^|,)avb=vbmeta_system(,|$)/ || $5 ~ /(^|,)avb_keys=/) exit 1
        }
        END { if (seen["erofs"] != 1 || seen["ext4"] != 1) exit 1 }
    ' "$work/axion-fstab"
fi
if [[ -n $helper_digest ]]; then
    cpio -i --quiet --to-stdout "lib/modules/$release/modules.load" < "$work/android.cpio" > "$work/modules.load"
    awk '{ sub(/^.*\//, ""); sub(/\.ko$/, ""); gsub(/-/, "_"); print }' "$work/modules.load" > "$work/module-names"
    jq -er '.android_bootstrap.first_stage_module_names[]' "$manifest" | cmp - "$work/module-names"
    while IFS= read -r module; do grep -Fxq "${module%.zst}" "$work/modules.load"; done <<< "$memory_modules"
fi
for driver in "${drivers[@]}"; do
    member=lib/modules/$release/kernel/$driver.ko
    cpio -i --quiet --to-stdout "$member" < "$work/android.cpio" > "$work/early-module"
    [[ -s $work/early-module ]]
    packaged_module=$work/usr/$member.zst
    vermagic=$(modinfo -F vermagic "$packaged_module")
    [[ ${vermagic%% *} == "$release" ]]
    zstd -qdc -- "$packaged_module" | cmp - "$work/early-module"
done

mv -T --no-clobber -- "$proof" "$output"
[[ ! -e $proof ]]
