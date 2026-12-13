#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Add the capture and optional write targets to a dedicated provisioning initramfs staging tree.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 || $# == 3 ]] || { echo 'Usage: stage-capture.sh INITRAMFS_ROOT AARCH64_CAPTURE_TOOL [AARCH64_WRITE_TOOL]' >&2; exit 2; }
root=$(realpath -e -- "$1")
capture=$(realpath -e -- "$2")
writer=
if [[ $# == 3 ]]; then writer=$(realpath -e -- "$3"); fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
[[ $root != / && -r $root/etc/initrd-release &&
   -x $root/usr/lib/systemd/systemd && -x $root/usr/bin/udevadm &&
   -x $root/usr/libexec/senemos-uke/uke-usb-network ]]

verify_binary() {
    local binary=$1 dynamic library
    [[ -x $binary ]]
    readelf -h "$binary" | grep -E 'Machine:[[:space:]]+AArch64$' >/dev/null
    dynamic=$(readelf -d "$binary")
    while IFS= read -r library; do
        [[ $library =~ ^[A-Za-z0-9_.+-]+$ && ( -r $root/usr/lib64/$library || -r $root/usr/lib/$library ) ]] ||
            { printf 'Provisioning initramfs is missing %s.\n' "$library" >&2; exit 1; }
    done < <(sed -n 's/^.*Shared library: \[\([^]]*\)\].*$/\1/p' <<< "$dynamic")
}

verify_binary "$capture"
if [[ -n $writer ]]; then verify_binary "$writer"; fi
install -m755 "$capture" "$root/usr/libexec/uke-gpt-capture"
install -m644 "$here"/uke-provision-capture.{service,target} "$here/uke-provision-gadget.service" \
    "$root/usr/lib/systemd/system/"
printf '%s\n' 'senemos.boot=provision-v1 rd.systemd.unit=uke-provision-capture.target'
if [[ -n $writer ]]; then
    install -m755 "$writer" "$root/usr/libexec/uke-gpt-write"
    install -m644 "$here"/uke-provision-write.{service,target} "$root/usr/lib/systemd/system/"
    printf '%s\n' 'senemos.boot=provision-write-v1 rd.systemd.unit=uke-provision-write.target'
fi
