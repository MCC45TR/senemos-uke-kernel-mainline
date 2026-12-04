#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 4 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO DISPATCHER ARM64_STATIC_INIT NEW_OUTPUT" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
work=$(realpath -m -- "$4")
mkdir -m700 -- "$work"
cd -- "$work"
ln -s -- "$init" init
cat > fixture.list <<'EOF'
file /init init 0750 0 0
dir /first_stage_ramdisk 0755 0 0
file /first_stage_ramdisk/fstab.qcom fstab 0644 0 0
EOF
cat > reference <<'EOF'
system /system erofs ro wait,logical,slotselect,first_stage_mount,avb=vbmeta_system,avb_keys=/avb/gsi.avbpubkey
system /system ext4 ro wait,logical,slotselect,first_stage_mount,avb=vbmeta_system,avb_keys=/avb/gsi.avbpubkey
vendor /vendor erofs ro wait,logical,slotselect,first_stage_mount,avb=vbmeta
vendor /vendor ext4 ro wait,logical,slotselect,first_stage_mount,avb=vbmeta
product /product ext4 ro wait,logical,slotselect,first_stage_mount,avb=vbmeta_system
EOF

prepare() {
    local hash
    "$generator" -t 0 fixture.list | gzip -n > fixture.cpio.gz
    hash=$(sha256sum < fixture.cpio.gz)
    bash "$repo/boot/initramfs/android/prepare-first-stage.sh" combined \
        "$dispatcher" fixture.cpio.gz "${hash%% *}" "$1"
}

cp -- reference fstab
prepare positive
for case_name in repeated-filesystem conflicting-chain conflicting-keys duplicate-avb; do
    case $case_name in
        repeated-filesystem) cat reference <(head -n1 reference) > fstab ;;
        conflicting-chain) sed '4s/avb=vbmeta$/avb=vbmeta_system/' reference > fstab ;;
        conflicting-keys) sed '2s/gsi\.avbpubkey/another.avbpubkey/' reference > fstab ;;
        duplicate-avb) sed '4s/$/,avb/' reference > fstab ;;
    esac
    if prepare "$case_name" > "$case_name.log" 2>&1; then
        printf 'Accepted invalid fstab case %s\n' "$case_name" >&2
        exit 1
    fi
    [[ ! -e $case_name ]]
done
