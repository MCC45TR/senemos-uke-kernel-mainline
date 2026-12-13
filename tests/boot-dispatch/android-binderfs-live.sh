#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Explicit device test only. Pass the accepted release, slot and config digest
# from the verified signed RPM. An optional fourth argument is the SHA-256
# of the same RPM's helper with --check-shared-memory support.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ ( $# == 3 || $# == 4 ) && $1 =~ ^([0-9]+[.][0-9]+[.][0-9]+)-([0-9]+)-unstable$ ]] || exit 2
expected="senemos-uke-linux-kernel-mainline-unstable-core ${BASH_REMATCH[1]} ${BASH_REMATCH[2]}."
[[ $2 =~ ^[ab]$ && $3 =~ ^[0-9a-f]{64}$ ]] || exit 2
release=$1 slot=$2 digest=$3
if [[ $# == 4 ]]; then
    [[ $4 =~ ^[0-9a-f]{64}$ && ! $4 =~ ^0+$ ]] || exit 2
fi
[[ $EUID == 0 && $(uname -m) == aarch64 && $(uname -r) == "$release" ]]
grep -zFxq xiaomi,uke /proc/device-tree/compatible
grep -zFxq qcom,sm7675 /proc/device-tree/compatible
[[ $(getenforce) == Enforcing && $(systemctl is-system-running) == running ]]
[[ ! -e /run/systemd/shutdown/scheduled && $(systemctl --failed --no-legend | wc -l) == 0 ]]
if pgrep -x 'dnf|dnf5|rpm|fastboot' >/dev/null; then exit 1; fi
ukectl update status --json | jq -e --arg release "$release" --arg slot "$slot" '
    .complete and .running_kernel==$release and .current_slot==$slot and
    .next_boot_slot==$slot and .pending_slot_switch==false' >/dev/null
cfg=/usr/lib/modules/$release/config
owner=$(rpm -qf --qf '%{NAME} %{VERSION} %{RELEASE} %{ARCH}\n' "$cfg")
[[ $owner == "$expected"fc*' aarch64' && $owner != *$'\n'* ]]
[[ $(sha256sum <"$cfg" | cut -d' ' -f1) == "$digest" ]]
[[ $(gzip -dc /proc/config.gz | sha256sum | cut -d' ' -f1) == "$digest" ]]
[[ $(awk '/MemAvailable/{print $2}' /proc/meminfo) -gt 1048576 ]]
[[ -d /tmp && ! -L /tmp ]]
for tool in strace socat timeout unshare mount umount findmnt; do
    command -v "$tool" >/dev/null
done
check_parent() {
    if grep -q ' - binder ' /proc/self/mountinfo;then exit 1;fi
    for name in binder binderfs binder-control hwbinder vndbinder; do
       [[ ! -e /dev/$name && ! -L /dev/$name ]]
    done
}
check_parent
if [[ $# == 4 ]]; then
    for option in MODULE_SIG_FORCE ASHMEM ASHMEM_C SHMEM MEMFD_CREATE MEMFD_ASHMEM_SHIM; do
        grep -Fxq "CONFIG_$option=y" "$cfg" || { echo "Missing CONFIG_$option=y" >&2; exit 1; }
    done
    dir=/usr/share/senemos/uke/$release/unified
    helper=$dir/axion-boot-modules
    [[ -f $helper && -x $helper && ! -L $helper && -c /dev/ashmem && -r /sys/class/misc/ashmem/dev ]]
    [[ $(rpm -qf --qf '%{NAME} %{VERSION} %{RELEASE} %{ARCH}\n' "$helper") == "$owner" ]]
    # Pin the file checked against the external digest until execution ends.
    exec {client}<"$helper"
    binary=/proc/self/fd/$client
    [[ $(sha256sum <"$binary" | cut -d' ' -f1) == "$4" ]]
    page=$(getconf PAGESIZE)
    [[ $page == 4096 || $page == 16384 || $page == 65536 ]]
    report=$(cd "$dir" && timeout -k 1s 5s "$binary" --check-shared-memory)
    exec {client}<&-
    printf '%s\n' "$report"
    expected="shared-memory path=libcutils bytes=$page result=pass"
    expected+=$'\n'"shared-memory path=memfd bytes=$page purged=0 result=pass"
    expected+=$'\n'"shared-memory path=ashmem bytes=$page purged="
    [[ $report == "$expected"[01]" result=pass" ]]
    check_parent
fi
export UKE_PARENT_NS UKE_PARENT_IPC
UKE_PARENT_NS=$(readlink /proc/self/ns/mnt)
UKE_PARENT_IPC=$(readlink /proc/self/ns/ipc)
status=0
timeout --kill-after=2s 16s unshare --mount --ipc --propagation private /bin/bash -seu <<'PRIVATE' || status=$?
set -o pipefail
umask 077
[[ $(readlink /proc/self/ns/mnt) != "$UKE_PARENT_NS" && $(readlink /proc/self/ns/ipc) != "$UKE_PARENT_IPC" ]]
[[ $(findmnt -T /tmp -no PROPAGATION) == private ]]
mount -in -t tmpfs -o nosuid,nodev,noexec,size=1m,nr_inodes=128,mode=0700 tmpfs /tmp
trap 'for dir in /tmp/second /tmp/first /tmp;do umount -in "$dir" 2>/dev/null || :;done' EXIT
mkdir -m700 /tmp/first /tmp/second
for dir in first second; do
   mount -in -t binder -o nosuid,noexec binder "/tmp/$dir"
   test "$(findmnt -nro FSTYPE -M "/tmp/$dir")" = binder
   for feature in oneway_spam_detection extended_error freeze_notification transaction_report; do
      [[ $(<"/tmp/$dir/features/$feature") == 1 ]]
   done
   echo "$dir reports four Binder features"
   for name in binder-control binder hwbinder vndbinder; do
      file=/tmp/$dir/$name
      [[ -c $file ]]
      stat -c '%t:%T' "$file" >>/tmp/ids
      [[ $name != binder-control ]] || continue
      # _IOWR('b', 9, struct binder_version) on arm64. The transport may
      # also issue terminal ioctls. Count only this call for this node.
      timeout -k 0.45s 1.5s strace -qq -y -e trace=ioctl -o /tmp/trace \
          socat -T0.15 -t0.15 -u /dev/null "OPEN:$file,ioctl-intp=0xc0046209:0"
      awk -v node="<$file>, BINDER_VERSION, " '
          /^ioctl\(/ && index($0,node) {calls++; if (/ = 0$/) ok++}
          END {exit !(calls == 1 && ok == 1)}
      ' /tmp/trace
      echo "$dir/$name BINDER_VERSION succeeded"
   done
done
test "$(sort -u /tmp/ids|wc -l)" = 8
echo 'eight distinct character devices'
umount -in /tmp/second
umount -in /tmp/first
umount -in /tmp
trap - EXIT
PRIVATE
check_parent
[[ $(getenforce) == Enforcing ]]
printf 'Fedora parent unchanged. Result %s\n' "$status"
exit "$status"
