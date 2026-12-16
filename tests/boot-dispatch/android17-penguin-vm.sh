#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Linux boot only. Guest GPT lives in an unprivileged temporary file.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 1 ]] || { echo "Usage: $0 SENEMOS_OUTPUT" >&2;exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
dev=$(realpath -e "$1")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
(cd "$dev";sha256sum --strict --quiet -c SHA256SUMS)
[[ $(<"$dev/kernel.release") == 7.3.9-uke-local ]]
for option in CONFIG_INITRAMFS_FORCE=y 'CONFIG_INITRAMFS_SOURCE=""' CONFIG_EXT4_FS=y CONFIG_EFI_PARTITION=y CONFIG_VIRTIO_BLK=y;do
    grep -Fxq "$option" "$dev/config"
done
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir -p sysroot/{sbin,dev,proc,sys,run,tmp}
clang --target=aarch64-linux-gnu -static -nostdlib -fuse-ld=lld \
    -o sysroot/sbin/init "$here/android17-penguin-pid1.S"
truncate -s 80M boot.raw
printf 'label: gpt\nstart=2048, size=131072, type=L, name="linux"\n'|sfdisk boot.raw >/dev/null
mkfs.ext4 -qF -b4096 -E offset=1048576 -d sysroot boot.raw 16384
export TMPDIR="$work"
timeout -k 3 55 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1536M \
    -accel tcg -no-reboot -nodefaults -display none -monitor none -serial stdio -nic none \
    -kernel "$dev/Image" -drive if=none,id=os,format=raw,file=boot.raw,snapshot=on \
    -device virtio-blk-device,drive=os 2>&1 | tee boot.log
tr -d '\r' < boot.log | grep -Fx 'Linux VM PID 1 release=7.3.9-uke-local'
grep -Fq 'reboot: Power down' boot.log
echo 'PASS Linux root mount, PID 1 and power down. Android boot remains separate.'
