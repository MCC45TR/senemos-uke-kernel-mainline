#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build canonical Uke headers from reviewed components. Use the same
# layout for initial assembly and the independent pre-signing readback.
penguin_v4_components() {
    local image=$1 generic=$2 platform=$3 board=$4 out=$5
    penguin_v4_auxiliaries "$generic" "$platform" "$board" "$out"
    # Standalone uses a zero OS word. Never rewrap a shared Senemos boot.
    mkbootimg --header_version 4 --kernel "$image" --output "$out/boot.img"
}

penguin_v4_auxiliaries() {
    local generic=$1 platform=$2 board=$3 out=$4
    [[ $(sha256sum <"$board/dtb" |cut -d' ' -f1) == 77a857cfd1c67e76588d05051b836c756c4a5236a89e258c3a95a1e48ce1c21b ]]
    [[ $(sha256sum <"$board/bootconfig" |cut -d' ' -f1) == a821ef8a65487a850744194ff8c9749d526b11dd1762a56119188883603e5cb5 ]]
    # The OS fields remain zero. The primary AVB carries both properties.
    mkbootimg --header_version 4 --ramdisk "$generic" --output "$out/init_boot.img"
    mkbootimg --header_version 4 --pagesize 4096 --base 0 --kernel_offset 0x8000 \
        --ramdisk_offset 0x1000000 --tags_offset 0x100 --dtb_offset 0x1f00000 \
        --dtb "$board/dtb" --vendor_cmdline bootconfig --vendor_bootconfig "$board/bootconfig" \
        --ramdisk_type platform --ramdisk_name '' --vendor_ramdisk_fragment "$platform" \
        --vendor_boot "$out/vendor_boot.img"
}
