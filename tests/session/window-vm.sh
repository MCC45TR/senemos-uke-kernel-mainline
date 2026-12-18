#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run the grant fixture with a real Binder driver, without any host device.
set -Eeuo pipefail
umask 077
[[ $# == 4 || $# == 5 ]] || { echo "Usage: $0 CANVAS_ROOT GEN_INIT_CPIO STATIC_ARM64_INIT ARM64_IMAGE [BINDER_TEST_RUNNER]" >&2; exit 2; }
art=$(realpath -e -- "$1")
gen=$(realpath -e -- "$2")
kernel=$(realpath -e -- "$4")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cp "$3" "$tmp/init"
if [[ $# == 5 ]]; then cp "$5" "$tmp/window-test"; fi
cd "$tmp"
"$gen" - >initrd <<CPIO
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /tmp 01777 0 0
file /init init 0755 0 0
CPIO
mkdir -p root/data/{local,dalvik-cache/arm64}
cp -a --reflink=auto "$art"/{apex,system,abi} root/
cp -a --reflink=auto "$art/generated" root/linkerconfig
cp -a --reflink=auto "$art/app" root/data/local/tmp
[[ ! -e root/system/bin/window-test ]]
if [[ $# == 5 ]]; then
    install -m 0555 window-test root/system/bin/
    # Only the test guest's copies. Both ART processes need read access.
    find root -type d -exec chmod 0755 {} +
    find root -type f -exec chmod a+r {} +
    chmod 0755 root/system/bin/canvas-test root/apex/com.android.runtime/bin/linker64
fi
(cd root && find . -print0 | cpio --null --quiet -o -H newc --owner=0:0) >>initrd
timeout -k 3 130 "$qemu" -machine virt,gic-version=3,virtio-mmio-transports=1 -cpu max -smp 2 -m 4096M -accel tcg \
    -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio \
    -kernel "$kernel" -initrd initrd -append 'console=ttyAMA0 rdinit=/init quiet panic=-1 uke.window=guest' \
    2>&1 | tee log
grep -qF 'PASS Android window grant parcel, shutdown and close decisions' log
grep -qF 'PASS window manager boot, exclusive profile, switch while binding and cutoff' log
if [[ $# == 5 ]]; then
    grep -qF 'PASS second ART grant on the same observer after worker teardown' log
    grep -qF 'PASS ARM64 system worker received fresh window request and released grant' log
    grep -qF 'PASS withdrawal, competing request, stale confirmation, keep and close' log
    grep -qF 'PASS Android kept the window after an unanswered close request' log
    grep -qF 'PASS Binder window offer, sealed frame, confirmation and retirement' log
    grep -qF 'PASS Android Binder UID, descriptor, shutdown and owner death' log
    grep -qF 'PASS Android Binder reply from second process' log
    grep -qF 'Android window client status 0' log
fi
grep -qF 'Android window VM status 0' log
