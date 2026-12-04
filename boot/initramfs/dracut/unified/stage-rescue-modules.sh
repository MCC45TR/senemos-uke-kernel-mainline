#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Add the verified device-mapper closure to a staged Fedora initramfs.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 6 || ( $# == 7 && $7 == --axion-rescue ) ]] || {
    echo "Usage: ${0##*/} STAGED_FEDORA_ROOT KERNEL_TREE MODULE_ROOT INVENTORY CERTIFICATE RELEASE [--axion-rescue]" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(realpath -e -- "$1")
tree=$(realpath -e -- "$2")
modules=$(realpath -e -- "$3")
inventory=$(realpath -e -- "$4")
certificate=$(realpath -e -- "$5")
release=$6
[[ $root != / && $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ && ${modules##*/} == "$release" ]]
target=$root/usr/lib/modules/$release
[[ $(realpath -e -- "$target/kernel/drivers/md") == "$target/kernel/drivers/md" && -f $target/modules.dep ]]

work=$(mktemp -d "${root}.rescue-modules.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
inventory_hash=$(sha256sum < "$inventory")
certificate_hash=$(sha256sum < "$certificate")
jq -n --arg release_id "$release" --arg module_inventory_sha256 "${inventory_hash%% *}" \
    --arg module_certificate_sha256 "${certificate_hash%% *}" '
        {schema_version:1, architecture:"aarch64", $release_id, $module_inventory_sha256, $module_certificate_sha256}
    ' > "$work/modules.json"
printf 'kernel/drivers/md/%s.ko.zst\n' dm-mod dm-bufio dm-verity > "$work/load"
cp -- "$work/load" "$work/verify-load"
if [[ $# == 7 ]]; then
    rescue_dir=$root/usr/lib/uke-axion-rescue
    [[ $(realpath -m -- "$rescue_dir") == "$rescue_dir" && ! -e $rescue_dir/modules && ! -L $rescue_dir/modules ]]
    {
        printf '%s\n' kernel/drivers/{phy/qualcomm/phy-qcom-qmp-ufs,soc/qcom/qcom_ice,ufs/host/ufs-qcom}.ko.zst
        cat -- "$work/load"
    } > "$work/verify-load"
fi
bash "$here/../../android/prepare-first-stage-modules.sh" \
    "$tree" "$tree/native-profile/tests/kernel-module-signatures-contract.sh" "$modules" "$inventory" \
    "$certificate" "$work/modules.json" "$work/verify-load" "$work/verified"

while IFS= read -r path; do
    zstd -qdc -- "$modules/$path" | cmp - "$work/verified/ramdisk/lib/modules/$release/${path%.zst}"
    if [[ -e $target/$path || -L $target/$path ]]; then
        [[ -f $target/$path && ! -L $target/$path ]]
        cmp -- "$modules/$path" "$target/$path"
    fi
done < "$work/load"
while IFS= read -r path; do
    if [[ ! -e $target/$path ]]; then install -m0644 -- "$modules/$path" "$target/$path"; fi
done < "$work/load"
depmod -b "$root" "$release"
modprobe -C /dev/null -d "$root" -S "$release" --show-depends dm_verity > "$work/dependencies"
awk -v prefix="insmod $root/lib/modules/$release/" '
    index($0, prefix) != 1 { exit 1 }
    { sub(/[[:space:]]+$/, ""); print substr($0, length(prefix) + 1) }
' "$work/dependencies" | cmp - "$work/load"

if [[ $# == 7 ]]; then
    verified=$work/verified/ramdisk/lib/modules/$release
    awk '
        NR == FNR { sub(/\.zst$/, ""); position[$0] = FNR; next }
        { sub(/:$/, "", $1) }
        { for (i = 2; i <= NF; i++) if (position[$i] >= position[$1]) exit 1 }
    ' "$work/verify-load" "$verified/modules.dep"
    mkdir -p -- "$rescue_dir"
    mkdir -- "$work/raw"
    while IFS= read -r path; do
        filename=${path##*/}
        install -m0644 -- "$verified/${path%.zst}" "$work/raw/${filename%.zst}"
    done < "$work/verify-load"
    mv -T --no-clobber -- "$work/raw" "$rescue_dir/modules"
    [[ ! -e $work/raw ]]
fi
