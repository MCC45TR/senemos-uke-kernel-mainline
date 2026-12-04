#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Link the final Image after the cumulative module and Fedora ramdisk build.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 ]] || {
    echo "Usage: ${0##*/} PREPARED_LINUX_TREE BUILD_OUTPUT COMPOSED_INITRAMFS JOBS" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
tree=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
compose=$(realpath -e -- "$3")
jobs=$4
[[ $jobs =~ ^[1-9][0-9]*$ ]]
ramdisk=$compose/unified-initramfs.cpio.gz
config=$build/.config
key=$build/certs/signing_key.x509
[[ -f $ramdisk && -f $config && -f $key && -f $build/certs/signing_key.pem ]]
grep -Fxq CONFIG_MODULE_SIG_FORCE=y "$config"
grep -Fxq CONFIG_ANDROID_BINDER_IPC=y "$config"
grep -Fxq CONFIG_ANDROID_BINDERFS=y "$config"
release=$(<"$build/include/config/kernel.release")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ ]]
expected=$(jq -er --arg release "$release" '
    select(.schema_version == 1 and .architecture == "aarch64" and .release_id == $release)
    | .initramfs_sha256 | select(test("^[0-9a-f]{64}$"))
' "$compose/unified-boot-manifest.json")
printf '%s  %s\n' "$expected" "$ramdisk" | sha256sum -c --strict --quiet

receipt=$(mktemp -d "$build/.uke-unified-link.XXXXXXXX")
trap 'find "$receipt" -depth -delete' EXIT
cp -- "$config" "$receipt/legacy.config"
sha256sum "$key" > "$receipt/signing-key.sha256"
release_flags=(ARCH=arm64 LLVM=1 LOCALVERSION="-${release#*-}")
restore_on_failure() {
    local status=$?
    trap - EXIT
    if ((status)) && ! cp -- "$receipt/legacy.config" "$config"; then
        printf 'The original link configuration is retained at %s\n' "$receipt/legacy.config" >&2
        exit 44
    fi
    find "$receipt" -depth -delete
    exit "$status"
}
trap restore_on_failure EXIT

bash "$here/set-unified-kernel-cmdline.sh" "$tree" "$config"
bash "$tree/scripts/config" --file "$config" --set-str INITRAMFS_SOURCE "$ramdisk"
# AxionOS init mounts binderfs and links to these three devices.
binder_devices=binder,hwbinder,vndbinder
bash "$tree/scripts/config" --file "$config" --set-str ANDROID_BINDER_DEVICES "$binder_devices"
make -C "$tree" O="$build" "${release_flags[@]}" olddefconfig
filter_link_options='^CONFIG_(ANDROID_BINDER_DEVICES|CMDLINE|INITRAMFS_SOURCE)='
cmp <(grep -Ev "$filter_link_options" "$receipt/legacy.config") \
    <(grep -Ev "$filter_link_options" "$config")
grep -Fxq -- "CONFIG_INITRAMFS_SOURCE=\"$ramdisk\"" "$config"
grep -Fxq -- "CONFIG_ANDROID_BINDER_DEVICES=\"$binder_devices\"" "$config"
[[ $(make -s -C "$tree" O="$build" "${release_flags[@]}" kernelrelease) == "$release" ]]

# The module build already established the common ABI and signing key.
make -C "$tree" O="$build" "${release_flags[@]}" -j"$jobs" Image
sha256sum -c --strict --quiet "$receipt/signing-key.sha256"
