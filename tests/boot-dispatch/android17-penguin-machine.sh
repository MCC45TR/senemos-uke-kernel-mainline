#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare an isolated PC QEMU build tree. Use only with the Android guest
# test. The Uke address is a guest IPA and is never mapped on the tablet.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $EUID != 0 && $(uname -m) == x86_64 ]] || {
    echo "Usage: $0 SIGNED_QEMU_SRPM NEW_DIRECTORY" >&2
    exit 2
}
srpm=$(realpath -e "$1")
out=$(realpath -e "$(dirname "$2")")/$(basename "$2")
[[ -f $srpm && ! -e $out && ! -L $out && $(stat -c%s "$srpm") -lt 268435456 ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1) > 8589934592 ))
cp --reflink=auto "$srpm" qemu.src.rpm
rpmkeys --checksig --verbose qemu.src.rpm >signature
grep -Fq 'key fingerprint: d924b10d3e810dabdd8b56b596e7e91491211fce: OK' signature
[[ $(rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}' qemu.src.rpm) == qemu-11.2.0-0.1.rc0.fc46 ]]
rpm2cpio qemu.src.rpm |cpio --quiet -i --to-stdout ./qemu-11.2.0-rc0.tar.xz >source.tar.xz
echo '1055588c7acb8b083ca69c3f8625ca240de823e6a34b02b16fa8cabeb1be49be  source.tar.xz' |sha256sum --strict -c -
mkdir -p result/source result/build
tar --extract --xz --no-same-owner --strip-components=1 -f source.tar.xz -C result/source
cd result/source
echo '10b8c52b9e938de026cbfd90a9063fa5ea503987d0650b7da0329a2ace4a105d  hw/arm/virt.c' |sha256sum --strict -c -
# Keep two 8 MiB virtual flash banks below the guest controller.
# The single sysbus xHCI uses XHCI_LEN_REGS and a level-high interrupt.
# USB storage gives Android the SCSI disk name its GPT policy expects.
sed -i -e '/\[VIRT_FLASH\].*0x08000000/s/0x08000000/0x01000000/' \
       -e '/\[VIRT_MMIO\].*0x0a000000/s/0x0a000000, 0x00000200/0x01d84000, 0x00004000/' \
       -e '/^static void create_virtio_devices(/,/^}/ {
           /MachineState \*ms = MACHINE(vms);/a\    if (vms->virtio_transports != 1) { error_report("Expected one xHCI transport"); exit(1); }
           s/"virtio-mmio"/"sysbus-xhci"/
           s|/virtio_mmio@|/usb@|
           s/GIC_FDT_IRQ_FLAGS_EDGE_LO_HI/GIC_FDT_IRQ_FLAGS_LEVEL_HI/
           s/"virtio,mmio"/"generic-xhci"/
       }' hw/arm/virt.c
echo '82de0aeec7942c4e41feb8401d2f19f8dc26fd0f28a9c061a8da846e1ce8da95  hw/arm/virt.c' |sha256sum --strict -c -
cd "$work"
mv -Tn result "$out"
[[ ! -e result ]]
