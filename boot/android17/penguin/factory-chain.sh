#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Call in a private work directory with the approved signed outputs.
# Keep the padded vbmeta files intact for the factory archive and VM disk.
source "$(dirname "${BASH_SOURCE[0]}")/../../image/axion-avb-signatures.sh"
source "$(dirname "${BASH_SOURCE[0]}")/../../image/avb-structure.sh"
source "$(dirname "${BASH_SOURCE[0]}")/boot-version.sh"

penguin_factory_chain() (
    local signed=$1 pin=$2 root_pin=$3 slot=$4 geometry=$5 recovery=$6 bits
    local work=$PWD
    digest(){ sha256sum <"$1" |cut -d' ' -f1; }
    [[ $pin =~ ^[a-f0-9]{64}$ && $root_pin =~ ^[a-f0-9]{64}$ && $slot =~ ^[ab]$ ]]
    cp "$signed"/{request.txt,vbmeta.img,vbmeta_system.img} .
    sha256sum request.txt vbmeta.img vbmeta_system.img >receipt
    [[ $(digest receipt) == "$pin" ]]
    grep -Fxq 'uke-standalone-v1' request.txt
    grep -Fxq "slot=$slot" request.txt
    grep -Fxq 'chain_location=1' request.txt
    uke_avb_structure vbmeta.img >/dev/null
    uke_avb_structure vbmeta_system.img >/dev/null
    verify_avb_rsa vbmeta.img 4096 root.avbpubkey
    [[ $(digest root.avbpubkey) == "$root_pin" ]]
    grep -Fxq "$root_pin  root.avbpubkey" request.txt
    grep -Fxq "$(digest vbmeta_system.img)  vbmeta_system.img" request.txt
    grep -Fxq "$(digest "$geometry")  geometry.json" request.txt
    grep -Fxq "$(digest "$recovery")  recovery.img" request.txt
    [[ $(jq -er .product "$geometry") == uke ]]
    avbtool info_image --image vbmeta.img >root.info
    penguin_check_boot_properties root.info boot vendor
    avbtool info_image --image vbmeta_system.img >child.info
    bits=$(sed -nE 's/^Algorithm: +SHA256_RSA(2048|4096)$/\1/p' child.info)
    [[ $bits == 2048 || $bits == 4096 ]]
    verify_avb_rsa vbmeta_system.img "$bits" child.avbpubkey
    grep -Fxq "$(digest child.avbpubkey)  child.avbpubkey" request.txt
    [[ $(extract_system_chain_key vbmeta.img "$bits" embedded.avbpubkey) == 1 ]]
    cmp embedded.avbpubkey child.avbpubkey
    awk '/Flags:/ && $NF!="0"{exit 1}' root.info child.info
    awk '/Partition Name:/ {print $NF}' root.info |sort |cmp - <(
        printf '%s\n' boot dtbo init_boot odm recovery system_dlkm vbmeta_system vendor vendor_boot vendor_dlkm)
    awk '/Partition Name:/ {print $NF}' child.info |sort |cmp - <(printf '%s\n' product system system_ext)
)
