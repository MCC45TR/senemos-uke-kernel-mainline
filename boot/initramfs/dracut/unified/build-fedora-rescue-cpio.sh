#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose the dedicated Fedora rescue initramfs from enrolled ARM64 inputs.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# == 14 || ( $# == 15 && ${15} == --fedora-usb-rescue ) ]] || {
    echo "Usage: ${0##*/} ENTRY_TREE ENTRY_SHA256 FEDORA_RUNTIME_ROOT RUNTIME_INVENTORY RUNTIME_SHA256 KERNEL_TREE MODULE_ROOT MODULE_INVENTORY CERTIFICATE RELEASE KERNEL_SOURCE GEN_INIT_CPIO NEW_CPIO_GZIP SOURCE_DATE_EPOCH [--fedora-usb-rescue]" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
entry=$(realpath -e -- "$1")
entry_digest=$2
runtime=$(realpath -e -- "$3")
runtime_inventory=$4
runtime_digest=$5
tree=$(realpath -e -- "$6")
modules=$(realpath -e -- "$7")
module_inventory=$(realpath -e -- "$8")
certificate=$(realpath -e -- "$9")
release=${10}
kernel_source=${11}
generator=$(realpath -e -- "${12}")
output=$(realpath -m -- "${13}")
epoch=${14}
module_profile=${15:---fedora-rescue}
entry_program=usr/libexec/uke-fedora-rescue-init
if [[ $module_profile == --fedora-usb-rescue ]]; then
    entry_program=usr/libexec/uke-fedora-usb-rescue-init
fi

[[ $entry != / && $runtime != / && $tree != / && $modules != / &&
    -d $entry && -d $runtime && -d $tree && -d $modules && -f $generator && -x $generator &&
    -f $runtime_inventory && ! -L $runtime_inventory && $runtime_digest =~ ^[0-9a-f]{64}$ &&
    -f $module_inventory && -f $certificate && $entry_digest =~ ^[0-9a-f]{64}$ &&
    ! -e ${13} && ! -L ${13} ]]
for input in "$entry" "$runtime" "$tree" "$modules"; do
    [[ $output != "$input/"* ]]
done
[[ $(readlink -- "$entry/init") == "$entry_program" ]] || {
    printf 'The Fedora rescue entry does not match the selected transport.\n' >&2
    exit 1
}
entry_files=("$entry_program" usr/lib/uke-fedora-rescue/{policy,key.pub,manifest.bytes,manifest.sig})
for file in SHA256SUMS "${entry_files[@]}"; do
    [[ -f $entry/$file && ! -L $entry/$file && $(realpath -e -- "$entry/$file") == "$entry/$file" ]]
done

work=$(mktemp -d -- "${output}.stage.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
root=$work/root
inputs=$work/inputs
install -d -m0755 -- "$root/dev" "$root/usr/"{bin,lib,lib64,libexec}
ln -s usr/lib "$root/lib"
ln -s usr/lib64 "$root/lib64"
mkdir -- "$inputs"

cp -- "$entry/SHA256SUMS" "$work/entry.sha256"
printf '%s  %s\n' "$entry_digest" "$work/entry.sha256" | sha256sum -c --strict --quiet
cp -- "$runtime_inventory" "$work/runtime.sha256"
cp -- "$entry/${entry_files[0]}" "$inputs/$entry_name"
for file in "${entry_files[@]:1}"; do
    cp -- "$entry/$file" "$inputs/${file##*/}"
done
{
    hash=$(sha256sum < "$inputs/$entry_name")
    printf '%s  %s\n' "${hash%% *}" "${entry_files[0]}"
    for file in "${entry_files[@]:1}"; do
        hash=$(sha256sum < "$inputs/${file##*/}")
        printf '%s  %s\n' "${hash%% *}" "$file"
    done
} | cmp - "$work/entry.sha256"

switch_root=$(realpath -e -- "$runtime/usr/bin/switch_root")
[[ -f $switch_root && $switch_root == "$runtime/usr/bin/"* ]]
cp -- "$switch_root" "$inputs/switch_root"
(
    cd -- "$inputs"
    sha256sum -- "$entry_name" switch_root policy key.pub manifest.bytes manifest.sig
) > "$inputs/SHA256SUMS"
digest=$(sha256sum < "$inputs/SHA256SUMS")
bash "$here/stage-rescue-runtime.sh" "$root" "$inputs" "${digest%% *}" "$release" "$kernel_source" \
    "$module_profile" "$runtime" "$work/runtime.sha256" "$runtime_digest"
bash "$here/stage-rescue-modules.sh" "$root" "$tree" "$modules" "$module_inventory" "$certificate" "$release" \
    "$module_profile"
bash "$here/../../make-initramfs-cpio.sh" "$root" "$generator" "$output" "$epoch"
