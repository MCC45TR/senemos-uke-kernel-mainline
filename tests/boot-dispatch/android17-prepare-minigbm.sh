#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Produce private VM inputs for the Android 17 allocator test. Never install.
set -Eeuo pipefail
export LC_ALL=C
umask 077
composer=
if [[ ${1:-} == --composer && $# == 8 ]]; then
    composer=$(realpath -e -- "$2")
    probe=$(realpath -e -- "$3")
    shift 3
fi
if [[ $# != 5 ]]; then
    echo "Usage: ${0##*/} [--composer DRM_INPUTS COMPOSER_CLIENT] ROM_POLICY_ROOT MINIGBM_SOURCE VENDOR CLIENT NEW_DIRECTORY" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
android=$here/../../boot/initramfs/android
rom=$(realpath -e -- "$1")
source_dir=$(realpath -e -- "$2")/cros_gralloc
vendor=$(realpath -e -- "$3")
client=$(realpath -e -- "$4")
out=$(realpath -m -- "$5")
[[ ! -e $5 && ! -L $5 && ! -e $out ]]
tmp=$(mktemp -d -- "$(dirname -- "$out")/.allocator.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
lock=$android/evolutionx-uke-20260821-qtee.json
[[ $(sha256sum < "$lock" | cut -d' ' -f1) == 3bdef2234cfe91500880b97b2125649ddd5f798eb7c32878e761fa7c2ed5b5e1 ]]
policy=(system/etc/selinux/{plat_sepolicy,mapping/202604}.cil
        system_ext/etc/selinux/{system_ext_sepolicy,mapping/202604}.cil
        product/etc/selinux/{product_sepolicy,mapping/202604}.cil
        vendor/etc/selinux/{plat_pub_versioned,vendor_sepolicy}.cil
        odm/etc/selinux/odm_sepolicy.cil system/etc/selinux/plat_sepolicy_genfs_202604.cil)
mkdir "$tmp/input"
cd "$tmp/input"
for path in "${policy[@]}"; do
    expected=$(jq -er --arg path "$path" '.policy.stock_files[$path]' "$lock")
    install -Dm600 "$rom/$path" "$path"
    [[ $(sha256sum < "$path" | cut -d' ' -f1) == "$expected" ]] || { echo "Unexpected $path" >&2; exit 1; }
done
testroot=$tmp/guest
mkdir "$testroot"
grep -Fxq 'allow hal_graphics_allocator_client hal_graphics_allocator_default_tmpfs:file { read write map getattr };' \
    "$here/../../boot/android17/msm/sepolicy/hal_graphics_allocator_default.te"
secilc -m -M true -G -c 30 -o "$testroot/precompiled_sepolicy" -f /dev/null \
    "${policy[@]}" "$here/android17-minigbm-vm.cil"

cd "$testroot"
install -Dm644 "$source_dir/aidl/allocator.rc" etc/init/allocator.rc
install -Dm644 -t etc/vintf/manifest "$source_dir/aidl/allocator.xml" "$source_dir/mapper_stablec/mapper.minigbm.xml"
install -m755 "$client" client
for path in bin/hw/android.hardware.graphics.allocator-service.minigbm \
            lib64/android.hardware.graphics.allocator-V3-ndk.so \
            lib64/{libdmabufheap,libminigbm_gralloc,libminigbm_gralloc4_utils}.so \
            lib64/hw/{gralloc,mapper}.minigbm.so; do
    mode=0644
    if [[ $path == bin/* ]]; then mode=0755; fi
    install -Dm"$mode" "$vendor/$path" "$path"
done
clients=(client)
if [[ -n $composer ]]; then
    while IFS=$'\t' read -r sum mode type path; do
        [[ $path =~ ^(lib64|bin/hw|etc/init|etc/vintf/manifest)/[a-zA-Z0-9_][a-zA-Z0-9_.-]+$ ]]
        install -Dm"$mode" "$composer/$path" "$path"
        [[ $(sha256sum < "$path" | cut -d' ' -f1) == "$sum" ]] || { echo "Unexpected $path" >&2; exit 1; }
    done < "$here/android17-vm-composer.tsv"
    install -m755 "$probe" composer-client
    clients+=(composer-client)
fi
for file in "${clients[@]}" bin/hw/* lib64/*.so lib64/hw/*.so; do
    readelf -hW "$file" | grep -Eq 'Machine: +AArch64$'
done
sha256sum "${clients[@]}" bin/hw/* lib64/*.so lib64/hw/*.so etc/init/* etc/vintf/manifest/* precompiled_sepolicy > SHA256SUMS
mv -Tn -- "$testroot" "$out"
[[ ! -e $testroot ]]
echo "Prepared disposable allocator VM inputs in $out"
