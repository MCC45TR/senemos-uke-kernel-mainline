#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Test a disposable, linked Fedora backup Image with no external initrd,
# storage, NIC or USB passthrough. The caller removes the parent pair.
set -Eeuo pipefail
umask 077
ulimit -c 0
export LC_ALL=C
[[ $EUID != 0 && $(uname -sm) == 'Linux x86_64' && $# == 4 ]] || {
    echo "Usage: $0 QEMU_SYSTEM_AARCH64 SHA256 PAIR_DIR BOOT_IMAGE_CODEC" >&2
    exit 2
}
guest=$(realpath -e -- "$1")
pair=$(realpath -e -- "$3")
codec=$(realpath -e -- "$4")
[[ -x $guest && -f $guest && -x $codec && -f $codec &&
   $2 =~ ^[a-f0-9]{64}$ && $(sha256sum <"$guest" |cut -c1-64) == "$2" ]]
[[ $pair == "$3" && $(stat -fc %T "$pair") == tmpfs && -d $pair/host &&
   ! -L $pair/host && ! -e $pair/host/local.key && ! -L $pair/host/local.key ]]
for dir in "$pair" "$pair/device" "$pair/host"; do
    [[ -d $dir && ! -L $dir && $(stat -c '%u:%a' "$dir") == "$EUID:700" ]]
done
boot=$pair/device/backup.img
[[ -f $boot && ! -L $boot && $(stat -c '%u:%a:%h:%s' "$boot") == "$EUID:600:1:100663296" ]]
cmp "$pair/device/local.pem" "$pair/host/peer.pem"
cmp "$pair/host/local.pem" "$pair/device/peer.pem"
(( $(df -Pk "$pair" |awk 'NR==2{print $4}') >= 256*1024 ))
awk '/^MemAvailable:/ {ok=$2>=4*1024*1024} END{exit !ok}' /proc/meminfo
tmp=$(mktemp -d "$pair/.guest.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
export TMPDIR=$tmp
"$codec" extract "$boot" "$tmp/Image"
# Keep QMP stdin open until the guest exits. No host control socket.
mkfifo "$tmp/control"
exec 8<>"$tmp/control"
echo '{"execute":"qmp_capabilities"}' >&8
(
    ulimit -f 2048
    timeout -k 5 140 "$guest" -machine virt,gic-version=3,virtio-mmio-transports=1 \
        -cpu max -smp 2 -m 2G -accel tcg -nodefaults -no-reboot -nic none \
        -display none -monitor none -serial "file:$tmp/serial" -kernel "$tmp/Image" \
        -qmp stdio <&8 8>&- >"$tmp/qmp"
)
exec 8>&-
jq -es '([.[] |select(.event=="SHUTDOWN" or .event=="RESET")]|length)==1 and
        any(.[]; .event=="SHUTDOWN" and .data.guest==true and .data.reason=="guest-reset")
        and all(.[]; has("error")|not)' "$tmp/qmp" >/dev/null
# The forced quiet command line still emits systemd's boot marker and
# the final kernel message. Match them even on the same terminal line.
tr '\033\r' '\n' <"$tmp/serial" |awk '
    /;pid=1;.*;comm=systemd;type=boot/ {init++}
    /reboot: Restarting system/ && init == 1 {restart++}
    /Kernel panic|Oops:|Failed to execute|[Ii]nitramfs unpacking failed|[Ss]witching root/ {bad=1}
    END {exit (bad || init!=1 || restart!=1)}
'
echo 'PASS linked ARM64 backup Image reached systemd and requested reset without attached devices'
