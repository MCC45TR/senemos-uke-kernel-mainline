#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Use the reviewed, signed capture member and pinned ARM64 tools.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 11 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]]
emu=$(realpath -e -- "${SENEMOS_QEMU:?set SENEMOS_QEMU to a static ARM64 user emulator}")
[[ ${SENEMOS_QEMU_SHA256:-} =~ ^[0-9a-f]{64}$ && $(sha256sum <"$emu" |cut -c1-64) == "$SENEMOS_QEMU_SHA256" ]]
base=$(realpath -e "$(dirname "$0")/../..")
stage=$base/boot/image/provision/stage-fedora-backup.sh
tmp=$(mktemp -d /dev/shm/test-fedora.XXXXXXXX)
trap 'find "$tmp" -depth -delete' EXIT
(( $(df -B1 --output=avail "$tmp" |tail -1)>512*1024*1024 ))
pair=$("$base/tools/boot/pair-fedora-dualboot.sh" "$tmp")
d=$pair/device
file=$d/backup-private.cpio.gz
bad=$(printf %064d 0)
reject(){
    if "$stage" "$@" >/dev/null 2>&1; then exit 1; fi
    [[ ! -e $file ]]
}
reject "$@" "$pair/host"
reject "$1" "$bad" "${@:3}" "$d"
reject "$1" "$2" "$3" "$bad" "${@:5}" "$d"
reject "${@:1:5}" "$bad" "${@:7}" "$d"
reject "${@:1:8}" "$bad" "${@:10}" "$d"
reject "${@:1:10}" "$bad" "$d"
mkdir "$tmp/untrusted"
reject "${@:1:6}" "$tmp/untrusted" "${@:8}" "$d"
flags=$("$stage" "$@" "$d")
[[ $flags == 'senemos.boot=fedora-backup-v1 rd.systemd.unit=uke-fedora-backup.target' &&
   $(stat -c '%a:%h' "$file") == 600:1 ]]
sha256sum "$file" >"$tmp/original"
if "$stage" "$@" "$d" >/dev/null 2>&1; then exit 1; fi
sha256sum -c --quiet "$tmp/original"
gzip -dc "$file" |cpio --quiet -it |sort >"$tmp/paths"
diff -u - "$tmp/paths" <<'PATHS'
etc/uke-backup-pair
etc/uke-backup-pair/local.key
etc/uke-backup-pair/local.pem
etc/uke-backup-pair/peer.pem
usr/bin/e2image
usr/bin/fuser
usr/lib/systemd/system/uke-fedora-backup.service
usr/lib/systemd/system/uke-fedora-backup.target
usr/lib/systemd/system/uke-fedora-gadget.service
usr/libexec/uke-fedora-acm
usr/libexec/uke-fedora-source
PATHS
mkdir "$tmp/root"
gzip -dc "$1" | (cd "$tmp/root" && cpio -idm --quiet --no-absolute-filenames -f dev/console)
gzip -dc "$file" | (cd "$tmp/root" && cpio -idm --quiet --no-absolute-filenames)
cmp "$3" "$tmp/root/usr/libexec/uke-fedora-source"
cmp "$5" "$tmp/root/usr/bin/e2image"
cmp "${10}" "$tmp/root/usr/bin/fuser"
rpm2cpio "$8" |cpio -i --quiet --to-stdout './usr/libexec/senemos-uke/uke-usb-network' |
    cmp - "$tmp/root/usr/libexec/uke-fedora-acm"
for part in local.pem local.key peer.pem; do
    cmp "$d/$part" "$tmp/root/etc/uke-backup-pair/$part"
done
if cmp -s "$pair/host/local.key" "$tmp/root/etc/uke-backup-pair/local.key"; then exit 1; fi
systemd-analyze --root="$tmp/root" verify uke-fedora-backup.target uke-fedora-backup.service uke-fedora-gadget.service
unit=$tmp/root/usr/lib/systemd/system/uke-fedora-gadget.service
grep -Fxq 'ExecStart=/usr/libexec/uke-fedora-acm manual-on' "$unit"
grep -Fxq 'ExecStop=/usr/libexec/uke-fedora-acm manual-off' "$unit"
grep -Fxq 'AssertPathIsMountPoint=/sys/kernel/config' "$unit"
for key in Requires After; do grep -Eq "^$key=.* sys-kernel-config.mount$" "$unit"; done
# Resolve the real ARM64 binary against the captured libraries. Omit all
# private state, host devices, Type-C ports and networking in this test.
mkdir "$tmp/empty"
touch "$tmp/root/qemu" "$tmp/invalidtty"
mkdir -p "$tmp/proc/sys/kernel" "$tmp/sys/firmware/devicetree/base"
echo '7.3.9-4-unstable' >"$tmp/proc/sys/kernel/osrelease"
printf 'xiaomi,uke\0qcom,sm7675\0' >"$tmp/sys/firmware/devicetree/base/compatible"
run(){
    local rc=0
    local -a args=()
    if [[ -n $1 ]]; then args+=("$1"); fi
    timeout 10 bwrap --unshare-all --uid 0 --gid 0 --die-with-parent --cap-drop ALL \
        --ro-bind "$tmp/root" / --ro-bind "$tmp/proc" /proc --tmpfs /run --dev /dev --ro-bind "$tmp/sys" /sys \
        --ro-bind "$tmp/empty" /etc/uke-backup-pair --ro-bind "$emu" /qemu \
        --ro-bind "$tmp/invalidtty" /dev/ttyGS0 \
        --clearenv --setenv PATH /usr/bin /qemu "${4:-/usr/libexec/uke-fedora-acm}" "${args[@]}" \
        </dev/null >"$tmp/log" 2>&1 || rc=$?
    if [[ $rc != "$2" ]] || ! grep -Fq "$3" "$tmp/log";then cat "$tmp/log" >&2;exit 1;fi
}
run --identity 0 '"selected_kernel_release":true' /usr/bin/uke-boot-status
printf 'qcom,sm7675\0' >"$tmp/sys/firmware/devicetree/base/compatible"
run --identity 2 '"uke_compatible":false' /usr/bin/uke-boot-status
printf 'xiaomi,uke\0qcom,sm7675\0' >"$tmp/sys/firmware/devicetree/base/compatible"
echo 'PASS captured ARM64 identity command and foreign board refusal'
run unknown 2 'Usage: uke-usb-network'
run manual-on 69 'Manual CDC requires the full Type-C profile'
run manual-off 0 'MANUAL_ACM_DISABLED'
run -V 0 'fuser (PSmisc)' /usr/bin/fuser
echo 'PASS signed ARM64 manual ACM commands and refusal without Type-C'
echo "$flags senemos.debug=cdc-acm" >"$tmp/proc/cmdline"
run '' 1 'Conflicting backup command line' /usr/libexec/uke-fedora-source
echo "$flags rd.systemd.unit=uke-provision-write.target" >"$tmp/proc/cmdline"
run '' 1 'Unexpected backup target' /usr/libexec/uke-fedora-source
echo "$flags" >"$tmp/proc/cmdline"
run '' 1 'Expected the Uke USB serial line' /usr/libexec/uke-fedora-source
echo 'PASS production ARM64 source refuses debug, conflicting writer and fake tty'
echo 'PASS private backup member, pinned inputs and offline unit verification'
