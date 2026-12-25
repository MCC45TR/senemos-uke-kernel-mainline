#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Offline ARM64 guest. Requires the existing Senemos toolchain and storage DT.
set -euo pipefail
umask 077
here=$(dirname "$(realpath -e "$0")")
image=$(realpath -e "$1")
dtc=$(realpath -e "$2")
work=$(mktemp -d)
trap 'cd /; find "$work" -xdev -depth -delete' EXIT
cd "$work"
mkdir -p root/{sbin,sys,dev,mnt/vendor/persist} data/stability
sed -n 's/^+\s*RECORD(/RECORD(/p' "$here/change.patch" >records.inc
test "$(wc -l <records.inc)" = 35
while read -r file; do
    mkdir -p "data/$(dirname "$file")"
    case "$file" in
        display/LUT*) head -c 142137 /dev/urandom >"data/$file";;
        sensors/hwMisList*) : >"data/$file";;
        time/*) printf '12345678' >"data/$file";;
        *) printf 'example' >"data/$file";;
    esac
done < <(cut -d '"' -f2 -s records.inc)
printf old > data/stability/abnormal_poweroff_2024-01-03-10:00:00.txt
printf current > data/stability/abnormal_poweroff_2025-12-31-23:59:59.txt
printf ignored > data/stability/abnormal_poweroff_xxxx-01-01-00:00:00.txt
clang --target=aarch64-redhat-linux --sysroot="$SENEMOS_ARM64_ROOT" -fuse-ld=lld \
    -I. -static -Wall -Wextra -Werror -O2 "$here/pc-test.c" -o root/sbin/init
truncate -s 148M system.raw
sfdisk -q --sector-size 4096 system.raw <<'GPT'
label: gpt
unit: sectors

start=256, size=16384, name="linux"
start=16640, size=8192, name="persist"
start=24832, size=8192, name="other"
GPT
mke2fs -q -F -t ext4 -L UKE_LINUX -b 4096 -E offset=1048576 -d root system.raw 16384
for sector in 16640 24832; do
    mke2fs -q -F -t ext4 -b 4096 -E offset=$((sector*4096)) -d data system.raw 8192
done
"$dtc" -q -I dtb -O dts "$SENEMOS_VM_FEDORA_DTB" |
    sed -e '/compatible = "linux,dummy-virt";/s/"linux,dummy-virt"/"xiaomi,uke", "qcom,sm7675", "linux,dummy-virt"/' \
        -e '/ufshc@1d84000 {/,+1s/"simple-bus"/"simple-bus", "qcom,ufshc"/' |
    "$dtc" -q -I dts -O dtb -o fitted.dtb
qemu=$SENEMOS_VM_ROOT
for dtb in "$SENEMOS_VM_FEDORA_DTB" fitted.dtb; do
    expect='PASS foreign machine'
    if [[ $dtb = fitted.dtb ]]; then expect='PASS 35 records'; fi
    env TMPDIR="$work" LD_LIBRARY_PATH="$qemu/usr/lib64" timeout -k 3s 80s \
        "$qemu/usr/bin/qemu-system-aarch64" -L "$qemu/usr/share/qemu" \
        -machine virt,dtb-randomness=off -cpu max -smp 2 -m 1024 -nographic \
        -monitor none -nic none -no-reboot -kernel "$image" \
        -dtb "$dtb" -append 'bootconfig console=ttyAMA0' \
        -drive if=none,id=qa,format=raw,file=system.raw \
        -device virtio-blk-device,drive=qa,logical_block_size=4096,physical_block_size=4096,serial=UKE-STORAGE-ROOT \
        </dev/null >serial.log 2>&1 || { tail -40 serial.log; exit 1; }
    grep -aF "$expect" serial.log || { tail -40 serial.log; exit 1; }
    if grep -aE 'BUG:|Kernel panic|Oops:|WARNING: CPU:' serial.log; then exit 1; fi
done
