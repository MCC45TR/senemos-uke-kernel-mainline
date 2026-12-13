#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C
grep -zxq xiaomi,uke /proc/device-tree/compatible
[[ $(getconf PAGESIZE) == 4096 ]]
[[ $(cat /sys/class/power_supply/qcom-battmgr-usb/online) == 1 ]]
ukectl update status --json |
    jq -e '.kernel_approval.running_kernel_approved and (.pending_slot_switch == false)' >/dev/null
probe=/usr/libexec/uke-scoped-runtime-probe
[[ -x $probe ]]
exec 9>/run/lock/uke-qos-psi.lock
flock -n 9
work=$(mktemp -d /run/uke-psi.XXXXXXXX)
cpu_unit=uke-psi-cpu-$BASHPID.service
memory_unit=uke-psi-memory-$BASHPID.service
peer_unit=uke-psi-peer-$BASHPID.service
cleanup() {
    local rc=$?
    trap - EXIT
    systemctl stop "$cpu_unit" "$memory_unit" "$peer_unit" >/dev/null 2>&1 || :
    systemctl reset-failed "$cpu_unit" "$memory_unit" "$peer_unit" >/dev/null 2>&1 || :
    rm -f -- "$work"/{qos,pressure}
    rmdir -- "$work" || rc=4
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' HUP TERM

valid_samples=0
for request in 0 100 0 100 0 100; do
    rc=0
    timeout 3s taskset -c 0 "$probe" qos "$request" | tee -a "$work/qos" || rc=$?
    if ((rc == 0)); then
        valid_samples=$((valid_samples + 1))
    elif ((rc == 3)); then
        printf "Discarded a sample while another QoS request changed.\n"
    else
        exit "$rc"
    fi
done

printf "valid_qos_samples=%s\n" "$valid_samples"
systemd-run --quiet --unit="$peer_unit" --collect -p RuntimeMaxSec=12s \
    -p MemoryLow=16M /usr/bin/sleep 12
systemd-run --quiet --unit="$cpu_unit" --collect -p RuntimeMaxSec=10s \
    -p CPUQuota=70% -p CPUAffinity=0 -p StandardOutput=null -p StandardError=null \
    /usr/bin/bash -c 'yes & yes & wait'
cpu_group=$(systemctl show "$cpu_unit" -p ControlGroup --value)
[[ $cpu_group == /system.slice/"$cpu_unit" ]]
cpu_max=/sys/fs/cgroup$cpu_group/cpu.max
[[ -r $cpu_max ]]
baseline=$(cat "$cpu_max")
timeout 6s "$probe" pressure "/sys/fs/cgroup$cpu_group/cpu.pressure" | tee "$work/pressure"
grep -Fxq pressure_event=some "$work/pressure"
systemctl set-property --runtime "$cpu_unit" CPUQuota=20%
applied=$(cat "$cpu_max")
[[ $applied != "$baseline" ]]
systemctl set-property --runtime "$cpu_unit" CPUQuota=70%
[[ $(cat "$cpu_max") == "$baseline" ]]
printf 'cpu_quota_baseline=%s applied=%s restored=yes\n' "$baseline" "$applied"
systemctl stop "$cpu_unit"

rc=0
systemd-run --quiet --wait --unit="$memory_unit" -p RuntimeMaxSec=5s -p MemoryMax=64M \
    -p MemorySwapMax=0 -p OOMPolicy=stop "$probe" allocate 96 || rc=$?
[[ $rc != 0 ]]
result=$(systemctl show "$memory_unit" -p Result --value)
[[ $result == oom-kill ]]
systemctl is-active --quiet "$peer_unit"
printf 'memory_unit=%s sibling=active\n' "$result"
