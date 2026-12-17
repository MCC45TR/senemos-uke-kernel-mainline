#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only empty GPT fixtures. Model the Uke device names and partition
# capacities used by first stage. Never copy physical offsets or contents.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $EUID != 0 && $(uname -sm) == 'Linux x86_64' && $# == 1 && -d $1 && ! -L $1 ]]
cd "$1"
[[ $(stat -c '%u:%a' .) == "$EUID:700" && -z $(find . -mindepth 1 -print -quit) ]]
for n in 0 1 2 3 4 5;do
    mb=16
    case $n in 0) mb=11520;; 4) mb=1536;; 5) mb=40;;esac
    truncate -s "${mb}M" "lu$n.raw"
done
# The virtual userdata allocation is deliberately limited to 512 MiB.
sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel lu0.raw <<'GPT'
label: gpt
lu0.raw2 : size=32K, name=ssd
lu0.raw12 : size=4M, name=misc
lu0.raw17 : size=128K, name=vbmeta_system_a
lu0.raw18 : size=128K, name=vbmeta_system_b
lu0.raw21 : size=64M, name=metadata
lu0.raw31 : size=10752M, name=super
lu0.raw32 : size=512M, name=userdata
GPT
sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel lu4.raw <<'GPT'
label: gpt
lu4.raw6 : size=202M, name=modem_a
lu4.raw7 : size=4M, name=bluetooth_a
lu4.raw9 : size=64M, name=dsp_a
lu4.raw11 : size=96M, name=boot_a
lu4.raw14 : size=128K, name=vbmeta_a
lu4.raw15 : size=24M, name=dtbo_a
lu4.raw21 : size=96M, name=vendor_boot_a
lu4.raw22 : size=30M, name=qmcs
lu4.raw24 : size=100M, name=recovery_a
lu4.raw26 : size=8M, name=init_boot_a
lu4.raw34 : size=202M, name=modem_b
lu4.raw35 : size=4M, name=bluetooth_b
lu4.raw37 : size=64M, name=dsp_b
lu4.raw39 : size=96M, name=boot_b
lu4.raw42 : size=128K, name=vbmeta_b
lu4.raw43 : size=24M, name=dtbo_b
lu4.raw49 : size=96M, name=vendor_boot_b
lu4.raw51 : size=100M, name=recovery_b
lu4.raw53 : size=8M, name=init_boot_b
lu4.raw64 : size=32M, name=spunvm
GPT
sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel lu5.raw <<'GPT'
label: gpt
lu5.raw7 : size=32M, name=persist
GPT
