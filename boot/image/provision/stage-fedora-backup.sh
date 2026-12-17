#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Create a private second initramfs member for a one-time RAM boot.
# Never publish this member, the resulting kernel, or intermediate objects.
set -Eeuo pipefail
export LC_ALL=C
umask 077
ulimit -c 0
[[ $EUID != 0 && $(uname -sm) == 'Linux x86_64' && $# == 7 ]] || {
    echo 'Usage: stage-fedora-backup.sh CAPTURE.cpio.gz SHA256 SOURCE SHA256 E2IMAGE SHA256 DEVICE_PAIR_DIR' >&2
    exit 2
}
here=$(dirname "$(realpath -e -- "$0")")
device=$(realpath -e -- "$7")
[[ $device == "$7" && ${device##*/} == device && $(stat -fc %T "$device") == tmpfs &&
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
work=$(mktemp -d "$device/.stage.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
gzip -dc -- "$1" |cpio -it --quiet >"$work/base"
for path in etc/initrd-release usr/bin/e2fsck usr/bin/udevadm usr/lib/systemd/systemd \
            usr/libexec/senemos-uke/uke-usb-network usr/libexec/uke-gpt-capture; do
    grep -Fxq "$path" "$work/base"
done
if grep -Eq '^(etc/uke-backup-pair|usr/libexec/uke-(gpt-write|fedora-source)|usr/bin/e2image|usr/lib/systemd/system/uke-fedora-)' "$work/base"; then
    echo 'Expected the original capture-only profile' >&2
    exit 1
fi
for input in "$3" "$5"; do
    readelf -h "$input" |grep -E 'Machine:[[:space:]]+AArch64$' >/dev/null
    deps=$(readelf -d "$input" |sed -n 's/^.*Shared library: \[\([^]]*\)\].*$/\1/p')
    while read -r lib; do
        [[ $lib =~ ^[A-Za-z0-9_.+-]+$ ]]
        grep -Fxq -e "usr/lib64/$lib" -e "usr/lib/$lib" "$work/base"
    done <<< "$deps"
done
grep -aFq 'senemos.boot=fedora-backup-v1' "$3"
tree=$work/tree
install -Dm755 "$3" "$tree/usr/libexec/uke-fedora-source"
install -Dm755 "$5" "$tree/usr/bin/e2image"
check_file "$tree/usr/libexec/uke-fedora-source" "$4"
check_file "$tree/usr/bin/e2image" "$6"
install -Dm644 -t "$tree/usr/lib/systemd/system" "$here"/uke-fedora-backup.{target,service} \
    "$here/uke-fedora-gadget.service"
install -d -m700 "$tree/etc/uke-backup-pair"
install -m600 -t "$tree/etc/uke-backup-pair" "$device"/{local.key,local.pem,peer.pem}
# All parent directories already exist in the reviewed first member.
(
    cd "$tree"
    find etc/uke-backup-pair usr/bin/e2image usr/libexec/uke-fedora-source usr/lib/systemd/system/uke-fedora-* -print0 |
        sort -z |cpio --quiet -o -0 -H newc --reproducible --owner=0:0 |gzip -n -9
) >"$work/private.gz"
gzip -t "$work/private.gz"
ln "$work/private.gz" "$device/backup-private.cpio.gz"
echo 'senemos.boot=fedora-backup-v1 rd.systemd.unit=uke-fedora-backup.target'
