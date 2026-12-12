#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# One private regular file only. No raw writes, power-policy changes or device resets.
set -euo pipefail
export LC_ALL=C
umask 077
case "$#" in
    0) extended=0 ;;
    1) [[ $1 == --extended ]] || exit 2; extended=1 ;;
    *) exit 2 ;;
esac
source "$(dirname "$0")/ufs-window.inc"
[[ $EUID == 0 && $(uname -m) == aarch64 && $(getenforce) == Enforcing ]]
grep -zFxq xiaomi,uke /proc/device-tree/compatible
grep -zFxq qcom,sm7675 /proc/device-tree/compatible
[[ $(uname -r) == 7.3.8-*-unstable && $(systemctl is-system-running) == running ]]
systemctl is-active --quiet uke-charge-protection.service
[[ ! -e /run/systemd/shutdown/scheduled ]]
if pgrep -x "dnf|dnf5|rpm|fastboot" >/dev/null; then exit 12; fi
ukectl update status --json | jq -e --arg k "$(uname -r)" '
    .complete and .running_kernel==$k and (.current_slot==.next_boot_slot) and
    (.current_slot=="a" or .current_slot=="b") and .pending_slot_switch==false and
    .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel_verified and
    .kernel_approval.accepted_kernel==$k and .kernel_approval.candidate_kernel==null' >/dev/null
[[ $(cat /sys/devices/system/cpu/online) == 0-7 ]]
dev=$(readlink -e /dev/disk/by-partlabel/userdata)
[[ $(findmnt -nro MAJ:MIN -T /var/tmp) == "$(lsblk -dnro MAJ:MIN "$dev")" ]]
[[ $(findmnt -nro FSTYPE -T /var/tmp) == ext4 && $(stat -fc %S /var/tmp) == 4096 ]]
[[ $(blockdev --getss "$dev") == 4096 ]]
disk=$(lsblk -dnro PKNAME "$dev")
[[ $(readlink -e "/sys/class/block/$disk/device") == */1d84000.ufshc/* ]]
start=$(cat "/sys/class/block/${dev##*/}/start")
(( start % 8 == 0 ))
read -r free inodes < <(stat -fc '%a %d' /var/tmp)
(( free > 2097152 && inodes > 10000 ))
(( $(awk '/^MemAvailable:/{print $2}' /proc/meminfo) > 524288 ))
[[ $(cat /sys/class/power_supply/qcom-battmgr-bat/capacity) -ge 25 ]]
dir=$(mktemp -d /var/tmp/uke-mcq.XXXXXXXX)
file=$dir/payload
trace=
cleanup() {
    local rc=$?
    trap - EXIT
    if [[ -n $trace ]]; then
        echo 0 > "$trace/tracing_on" || rc=1
        rmdir "$trace" || rc=1
    fi
    rm -f -- "$file" || rc=1
    rmdir -- "$dir" || rc=1
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
health() {
    ukectl hardware ufs-health --json | ufs_health
}
validator=$(cat "$(dirname "$0")/ufs-queue-check.awk")
before=$(health)
echo "$before"
if ((extended)); then prepare=$(ufs_sample); fi
# Preallocate before the buffered write to improve the odds of one extent.
fallocate -l 33554432 "$file"
dd if=/dev/urandom of="$file" bs=1M count=32 conv=notrunc status=none
want=$(sha256sum <"$file")
sync -d "$file"
if ((extended)); then ufs_delta prepare "$prepare" "$(ufs_sample)"; fi
[[ $(stat -c %s "$file") == 33554432 ]]
extent() {
    filefrag -v -b4096 "$file" | awk '
        $1 ~ /^[0-9]+:$/ { n++ }
        $1=="0:" && $2=="0.." && $3=="8191:" && $4 ~ /^[0-9]+\.\.$/ &&
            $6=="8192:" && !/unwritten|unknown|delalloc/ {p=$4+0}
        END {if(n!=1 || !p)exit 1;print p}'
}
offset=$(extent)
first=$((start / 8 + offset))
[[ $first -gt $((start/8)) ]]
trace=$(mktemp -d /sys/kernel/tracing/instances/uke-mcq.XXXXXXXX)
echo 0 > "$trace/tracing_on"
echo 512 > "$trace/buffer_size_kb"
event=$trace/events/ufs/ufshcd_command
echo "opcode == 40 && lba >= $first && lba < $((first+8192))" > "$event/filter"
echo 1 > "$event/enable"
for jobs in 1 8;do
    echo > "$trace/trace"
    echo 1 > "$trace/tracing_on"
    result=$(timeout -k 2 10 fio --readonly --name=uke-mcq --filename="$file" \
        --allow_file_create=0 --direct=1 --ioengine=io_uring --rw=randread --bs=16k \
        --size=4m --offset_increment=4m --numjobs="$jobs" --iodepth=8 \
        --cpus_allowed=0-7 --cpus_allowed_policy=split --group_reporting --output-format=json)
    echo 0 > "$trace/tracing_on"
    jq -ce --argjson n "$jobs" '.jobs[0] |
        select(.error==0 and .read.io_bytes==4194304*$n and .write.io_bytes==0) |
        {workers:$n,bytes:.read.io_bytes,p99_ns:.read.clat_ns.percentile["99.000000"]} |
        select(.p99_ns>0)' <<< "$result"
    awk -v first="$first" -v blocks="$((jobs*1024))" -v workers="$jobs" \
        "$validator" "$trace/trace"
    awk '/^overrun:|^dropped events:/ {n++;if ($NF != 0) exit 1} END {if(n!=16)exit 1}' "$trace"/per_cpu/cpu*/stats
done
echo 0 > "$event/enable"
rmdir "$trace"
trace=
if ((extended)); then ufs_extended; fi
last=$(extent)
[[ $offset == "$last" ]]
[[ $(dd if="$file" bs=1M iflag=direct status=none|sha256sum) == "$want" ]]
after=$(health)
echo "$after"
jq -en --argjson a "$before" --argjson b "$after" '
    $a.errors==$b.errors and $a.critical_health_events==$b.critical_health_events' >/dev/null
echo 'Direct readback digest and controller error counters match'
