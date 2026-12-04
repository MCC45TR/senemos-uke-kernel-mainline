#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Project the forced command line after the cumulative hardware config.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]] || { echo "Usage: ${0##*/} PREPARED_LINUX_TREE CONFIG" >&2; exit 2; }
tree=$(realpath -e -- "$1")
config=$(realpath -e -- "$2")
[[ -f $tree/arch/arm64/kernel/uke-unified-bootargs.h ]]
for flag in CMDLINE_FORCE BOOT_CONFIG BOOT_CONFIG_FORCE INITRAMFS_FORCE; do
    grep -Fxq -- "CONFIG_$flag=y" "$config"
done

line=$(grep '^CONFIG_CMDLINE=' "$config")
pattern='^CONFIG_CMDLINE="([A-Za-z0-9_,./:= -]+)"$'
[[ $line =~ $pattern ]]
read -ra args <<<"${BASH_REMATCH[1]}"
neutral=(rdinit=/init senemos.boot=unified-v1)
init=0
root=0
for argument in "${args[@]}"; do
    case $argument in
        rdinit=/usr/lib/systemd/systemd) init=$((init + 1));;
        root=PARTLABEL=linux) root=$((root + 1));;
        ro|rw|rootfstype=*|rootflags=*|rootwait|rootwait=*|rootdelay=*|rd.*|systemd.*|splash|plymouth.*) ;;
        root=*|rdinit=*|androidboot.*|senemos.boot=*|senemos.root=*|senemos.super=*|senemos.role=*|resume=*|resume_offset=*)
            echo "Refusing conflicting kernel argument $argument" >&2
            exit 1;;
        *) neutral+=("$argument");;
    esac
done
[[ $init:$root == 1:1 ]]
bash "$tree/scripts/config" --file "$config" --set-str CMDLINE "${neutral[*]}"
grep -Fxq -- "CONFIG_CMDLINE=\"${neutral[*]}\"" "$config"
