#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Create a private second initramfs member for a one-time RAM boot.
# Never publish this member, the resulting kernel, or intermediate objects.
set -Eeuo pipefail
export LC_ALL=C
umask 077
ulimit -c 0
[[ $EUID != 0 && $(uname -sm) == 'Linux x86_64' && $# == 12 ]] || {
    echo 'Usage: stage-fedora-backup.sh CAPTURE.cpio.gz SHA256 SOURCE SHA256 E2IMAGE SHA256 CONTROL_RPMDB CONTROL_RPM SHA256 FUSER SHA256 DEVICE_PAIR_DIR' >&2
    exit 2
}
here=$(dirname "$(realpath -e -- "$0")")
device=$(realpath -e -- "${12}")
[[ $device == "${12}" && ${device##*/} == device && $(stat -fc %T "$device") == tmpfs &&
   $(stat -c '%u:%a' "$device") == "$EUID:700" ]]
for f in local.pem local.key peer.pem; do
    [[ -f $device/$f && ! -L $device/$f && $(stat -c '%u:%a:%h' "$device/$f") == "$EUID:600:1" ]]
done
openssl verify -purpose sslserver -CAfile "$device/local.pem" "$device/local.pem" >/dev/null
openssl verify -purpose sslclient -CAfile "$device/peer.pem" "$device/peer.pem" >/dev/null
openssl pkey -in "$device/local.key" -passin pass: -pubout |
    cmp - <(openssl x509 -in "$device/local.pem" -pubkey -noout)
check_file(){
    [[ -f $1 && ! -L $1 && $2 =~ ^[0-9a-f]{64}$ && $(sha256sum <"$1" |cut -c1-64) == "$2" ]]
}
check_file "$1" "$2"
check_file "$3" "$4"
check_file "$5" "$6"
check_file "$8" "$9"
check_file "${10}" "${11}"
[[ -d $7 && ! -L $7 ]]
work=$(mktemp -d "$device/.stage.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
# The legacy initrd helper is not the manual Type-C command provider.
# Use only the ACM entry point from the approved Control RPM, without
# running scriptlets or modifying the base capture or its debug service.
cp -- "$8" "$work/control.rpm"
check_file "$work/control.rpm" "$9"
rpmkeys --dbpath "$7" --checksig -v "$work/control.rpm" >"$work/signature"
grep -Eq 'Header OpenPGP .*signature.*: OK$' "$work/signature"
[[ $(rpm --dbpath "$7" -qp --qf '%{NAME}.%{ARCH}' "$work/control.rpm") == uke-control.aarch64 ]]
rpm2cpio "$work/control.rpm" |cpio -i --quiet --to-stdout './usr/libexec/senemos-uke/uke-usb-network' >"$work/acm"
grep -aFq 'Usage: uke-usb-network manual-on|manual-off|' "$work/acm"
gzip -dc -- "$1" |cpio -it --quiet >"$work/base"
for path in etc/initrd-release usr/bin/e2fsck usr/bin/udevadm usr/lib/systemd/systemd \
            usr/lib/systemd/system/sys-kernel-config.mount usr/bin/systemctl \
            usr/lib/systemd/system/{reboot.target,shutdown.target,systemd-reboot.service} usr/lib/systemd/systemd-shutdown \
            usr/bin/uke-boot-status usr/bin/modprobe usr/bin/mount usr/libexec/uke-gpt-capture; do
    grep -Fxq "$path" "$work/base"
done
if grep -Eq '^(etc/uke-backup-pair|usr/libexec/uke-(gpt-write|fedora-source|fedora-acm)|usr/bin/e2image|usr/lib/systemd/system/uke-fedora-)' "$work/base"; then
    echo 'Expected the original capture-only profile' >&2
    exit 1
fi
for input in "$3" "$5" "$work/acm" "${10}"; do
    readelf -h "$input" |grep -E 'Machine:[[:space:]]+AArch64$' >/dev/null
    deps=$(readelf -d "$input" |sed -n 's/^.*Shared library: \[\([^]]*\)\].*$/\1/p')
    while read -r lib; do
        [[ $lib =~ ^[A-Za-z0-9_.+-]+$ ]]
        grep -Fxq -e "usr/lib64/$lib" -e "usr/lib/$lib" "$work/base"
    done <<< "$deps"
done
grep -aFq 'senemos.boot=fedora-backup-v1' "$3"
tree=$work/tree
install -Dm755 "$work/acm" "$tree/usr/libexec/uke-fedora-acm"
install -Dm755 "$3" "$tree/usr/libexec/uke-fedora-source"
install -Dm755 "$5" "$tree/usr/bin/e2image"
# Older captures lack fuser. Reuse the verified executable in newer
# captures without shadowing any first-member file in the private archive.
programs=(usr/bin/e2image)
if grep -Fxq usr/bin/fuser "$work/base";then
    [[ $(grep -Fxc usr/bin/fuser "$work/base") == 1 ]]
    gzip -dc "$1" |cpio --quiet -itv usr/bin/fuser |grep -E '^-rwxr-xr-x[[:space:]]' >/dev/null
    gzip -dc "$1" |cpio --quiet -i --to-stdout usr/bin/fuser |cmp - "${10}"
else
    install -Dm755 "${10}" "$tree/usr/bin/fuser"
    check_file "$tree/usr/bin/fuser" "${11}"
    programs+=(usr/bin/fuser)
fi
check_file "$tree/usr/libexec/uke-fedora-source" "$4"
check_file "$tree/usr/bin/e2image" "$6"
install -Dm644 -t "$tree/usr/lib/systemd/system" "$here"/uke-fedora-backup.{target,service} \
    "$here/uke-fedora-gadget.service"
# The general splash failure handler starts a new slice during shutdown.
# Exclude it only for the two RAM transfer services.
for unit in uke-fedora-backup uke-fedora-gadget; do
    dropin=$tree/usr/lib/systemd/system/$unit.service.d
    mkdir "$dropin"
    ln -s /dev/null "$dropin/50-uke-boot-failure.conf"
done
install -d -m700 "$tree/etc/uke-backup-pair"
install -m600 -t "$tree/etc/uke-backup-pair" "$device"/{local.key,local.pem,peer.pem}
# All parent directories already exist in the reviewed first member.
(
    cd "$tree"
    find etc/uke-backup-pair "${programs[@]}" usr/libexec/uke-fedora-{acm,source} usr/lib/systemd/system/uke-fedora-* -print0 |
        sort -z |cpio --quiet -o -0 -H newc --reproducible --owner=0:0 |gzip -n -9
) >"$work/private.gz"
gzip -t "$work/private.gz"
ln "$work/private.gz" "$device/backup-private.cpio.gz"
echo 'senemos.boot=fedora-backup-v1 rd.systemd.unit=uke-fedora-backup.target'
