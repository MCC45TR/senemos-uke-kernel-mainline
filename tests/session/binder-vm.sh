#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
[[ $# == 3 ]] || { echo "usage: $0 GEN_INIT_CPIO STATIC_TEST_INIT X86_KERNEL" >&2; exit 2; }
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cp -- "$2" "$tmp/init"
"$1" - > "$tmp/initrd" <<CPIO
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0755 0 0
dir /stage 0755 0 0
file /init $tmp/init 0755 0 0
CPIO
timeout -k 3 40 "${QEMU_SYSTEM_X86_64:-qemu-system-x86_64}" -nodefaults -no-reboot \
    -display none -monitor none -serial stdio -machine pc,accel=kvm:tcg -m 256M -nic none \
    -kernel "$3" -initrd "$tmp/initrd" \
    -append 'console=ttyS0 rdinit=/init quiet panic=-1 uke.binder.test=pair' | tee "$tmp/output"
grep -qF 'PASS two sessions six Binder domains mapped UID 10000' "$tmp/output"
