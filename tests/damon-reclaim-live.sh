#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C
umask 077

usage() {
    printf 'Usage: %s stat|pageout\n' "$0" >&2
    exit 2
}

[[ $# == 1 ]] || usage
case "$1" in stat|pageout) ;; *) usage ;; esac
[[ $EUID == 0 ]] || { printf 'DAMON sysfs requires root.\n' >&2; exit 3; }
grep -zxq xiaomi,uke /proc/device-tree/compatible
ukectl update status --json |
    jq -e '.kernel_approval.running_kernel_approved and (.pending_slot_switch == false)' >/dev/null
[[ $(cat /sys/class/power_supply/qcom-battmgr-usb/online) == 1 ]]
[[ $(df -Pk /var/tmp | awk 'NR==2 {print $4}') -ge 262144 ]]
[[ $(awk '/MemAvailable:/ {print $2}' /proc/meminfo) -ge 524288 ]]
[[ -x /usr/libexec/uke-damon-reclaim-probe ]]
root=/sys/kernel/mm/damon/admin/kdamonds
exec 9>/run/lock/uke-damon-reclaim-test.lock
flock -n 9
[[ $(cat "$root/nr_kdamonds") == 0 ]] || {
    printf 'An existing DAMON session owns the sysfs configuration.\n' >&2
    exit 4
}

work=$(mktemp -d /var/tmp/uke-damon.XXXXXXXX)
daemon=$root/0
owns_config=false
pid=
write() {
    printf '%s\n' "$1" >"$2"
}
cleanup() {
    local rc=$?
    trap - EXIT
    if $owns_config; then
        if [[ -r $daemon/state && $(cat "$daemon/state") == on ]]; then
            write off "$daemon/state" || rc=46
        fi
        write 0 "$root/nr_kdamonds" || rc=47
    fi
    if [[ -n $pid ]]; then
        kill "$pid" 2>/dev/null || :
        wait "$pid" 2>/dev/null || :
    fi
    rm -f -- "$work"/{fixture,commands,probe.log}
    rmdir -- "$work" || rc=48
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' HUP TERM

printf 'mglru=%s action=%s\n' "$(cat /sys/kernel/mm/lru_gen/enabled)" "$1"
swap_before=$(awk '/^pswpout / {print $2}' /proc/vmstat)
# The file has private, unwritten extents. The workload maps it read-only.
fallocate -l 8M "$work/fixture"
mkfifo "$work/commands"
exec {command_fd}<>"$work/commands"
exec 8>"$work/probe.log"
/usr/libexec/uke-damon-reclaim-probe "$work/fixture" <&"$command_fd" >&8 &
pid=$!
exec 8>&-
for i in {1..20}; do
    grep -q '^pid=' "$work/probe.log" && break
    kill -0 "$pid"
    sleep .1
done
line=$(grep '^pid=' "$work/probe.log")
[[ $line =~ ^pid=([0-9]+)[[:space:]]start=([0-9]+)[[:space:]]middle=([0-9]+)[[:space:]]end=([0-9]+)$ ]]
[[ ${BASH_REMATCH[1]} == "$pid" ]]
start=${BASH_REMATCH[2]}
middle=${BASH_REMATCH[3]}
end=${BASH_REMATCH[4]}
(( middle - start == 4194304 && end - middle == 4194304 ))

write 1 "$root/nr_kdamonds"
owns_config=true
write 1 "$daemon/contexts/nr_contexts"
context=$daemon/contexts/0
write fvaddr "$context/operations"
write 5000 "$context/monitoring_attrs/intervals/sample_us"
write 100000 "$context/monitoring_attrs/intervals/aggr_us"
write 1000000 "$context/monitoring_attrs/intervals/update_us"
write 3 "$context/monitoring_attrs/nr_regions/min"
write 32 "$context/monitoring_attrs/nr_regions/max"
write 1 "$context/targets/nr_targets"
target=$context/targets/0
write "$pid" "$target/pid_target"
write 1 "$target/regions/nr_regions"
write "$middle" "$target/regions/0/start"
write "$end" "$target/regions/0/end"

write 1 "$context/schemes/nr_schemes"
scheme=$context/schemes/0
write 4096 "$scheme/access_pattern/sz/min"
write 4194304 "$scheme/access_pattern/sz/max"
write 0 "$scheme/access_pattern/nr_accesses/max"
write 6 "$scheme/access_pattern/age/min"
write 1000 "$scheme/access_pattern/age/max"
write "$1" "$scheme/action"
write 2 "$scheme/quotas/ms"
write 524288 "$scheme/quotas/bytes"
write 1000 "$scheme/quotas/reset_interval_ms"
write none "$scheme/watermarks/metric"
if [[ $1 == pageout ]]; then
    filters=$scheme/ops_filters
    [[ -w $filters/nr_filters ]] || filters=$scheme/filters
    write 1 "$filters/nr_filters"
    write anon "$filters/0/type"
    write Y "$filters/0/matching"
    write N "$filters/0/allow"
fi
write on "$daemon/state"
sleep 4
write update_schemes_stats "$daemon/state"
sleep .2
for key in nr_tried sz_tried nr_applied sz_applied qt_exceeds; do
    printf '%s=%s\n' "$key" "$(cat "$scheme/stats/$key")"
done
tried=$(cat "$scheme/stats/nr_tried")
write off "$daemon/state"
printf r >&"$command_fd"
wait "$pid"
pid=
grep -v '^pid=' "$work/probe.log"
swap_after=$(awk '/^pswpout / {print $2}' /proc/vmstat)
printf 'system_swap_pages_written_delta=%s\n' "$((swap_after - swap_before))"
(( tried > 0 )) || {
    printf "DAMON did not observe an eligible cold region.\n" >&2
    exit 5
}
