#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Add the capture and optional write targets to a dedicated provisioning initramfs staging tree.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 || $# == 3 ]] || { echo 'Usage: stage-capture.sh INITRAMFS_ROOT AARCH64_CAPTURE_TOOL [AARCH64_WRITE_TOOL]' >&2; exit 2; }
root=$(realpath -e -- "$1")
capture=$(realpath -e -- "$2")
writer=
if [[ $# == 3 ]]; then writer=$(realpath -e -- "$3"); fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
[[ $root != / && -r $root/etc/initrd-release &&
   -x $root/usr/lib/systemd/systemd && -x $root/usr/bin/udevadm &&
   -x $root/usr/bin/uke-boot-status && -x $root/usr/bin/modprobe &&
   -r $root/usr/lib/systemd/system/sys-kernel-config.mount &&
   ! -e $root/usr/libexec/uke-provision-acm && ! -L $root/usr/libexec/uke-provision-acm ]]

# Keep the dracut debug helper untouched. Only the signed Control entry
# point owns the manual ACM profile used by the provisioning targets.
control=${UKE_PROVISION_CONTROL_RPM:?Expected the reviewed Control RPM}
fuser=${UKE_PROVISION_FUSER:?Expected the reviewed ARM64 fuser}
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cp -- "$control" "$tmp/control.rpm"
install -m755 -- "$fuser" "$tmp/fuser"
(
    cd "$tmp"
    sha256sum -c --strict --quiet - <<'PINS'
5e60a9f53431b4bf6ea4dcf17b28588c60250b0de392aa4b43e5e51df2614141  control.rpm
d73d4a6534008afd153c21ca942d129f917ede4f96d98e25411f8bce81039a46  fuser
PINS
    rpm2cpio control.rpm |cpio -i --quiet --to-stdout ./usr/libexec/senemos-uke/uke-usb-network >acm
    echo '12275f1afb7fb613a6a594011d2975bd6ccf24a8625c205b92e2742f339c0a98  acm' |sha256sum -c --strict --quiet -
    chmod 755 acm
)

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
verify_binary "$tmp/acm"
verify_binary "$tmp/fuser"
if [[ -e $root/usr/bin/fuser || -L $root/usr/bin/fuser ]];then
    [[ -f $root/usr/bin/fuser && -x $root/usr/bin/fuser && ! -L $root/usr/bin/fuser ]]
    cmp "$tmp/fuser" "$root/usr/bin/fuser"
else
    install -m755 "$tmp/fuser" "$root/usr/bin/fuser"
fi
install -m755 "$tmp/acm" "$root/usr/libexec/uke-provision-acm"
install -m755 "$capture" "$root/usr/libexec/uke-gpt-capture"
install -m644 "$here"/uke-provision-capture.{service,target} "$here/uke-provision-gadget.service" \
    "$root/usr/lib/systemd/system/"
printf '%s\n' 'senemos.boot=provision-v1 rd.systemd.unit=uke-provision-capture.target'
if [[ -n $writer ]]; then
    install -m755 "$writer" "$root/usr/libexec/uke-gpt-write"
    install -m644 "$here"/uke-provision-write.{service,target} "$root/usr/lib/systemd/system/"
    printf '%s\n' 'senemos.boot=provision-write-v1 rd.systemd.unit=uke-provision-write.target'
fi
