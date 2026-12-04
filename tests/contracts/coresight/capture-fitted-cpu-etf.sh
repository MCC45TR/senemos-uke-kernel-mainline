#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077
ulimit -c 0
[[ ${expected_release:-} =~ ^7\.3\.7-[0-9]+-unstable$ && $(uname -r) == "$expected_release" ]]
[[ ${expected_slot:-} =~ ^[ab]$ && $(uname -m) == aarch64 && $(getenforce) == Enforcing ]]
[[ ${expected_cpu:-} =~ ^[0-7]$ && $(</sys/devices/system/cpu/online) == 0-7 ]]
boot_id=$(</proc/sys/kernel/random/boot_id)
[[ $boot_id =~ ^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$ ]]
[[ -z ${expected_boot_id:-} || $boot_id == "$expected_boot_id" ]]
grep -azFxq xiaomi,uke /sys/firmware/devicetree/base/compatible
ukectl update status --json | jq -e --arg slot "$expected_slot" '
    .complete and (.pending_slot_switch|not) and .current_slot==$slot and
    .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel_verified' >/dev/null
systemctl --quiet is-system-running
systemctl --quiet is-active uke-charge-protection.service
[[ -z $(pgrep -x 'dnf|dnf5|rpm|fastboot' || :) ]]
[[ ! -e /sys/bus/event_source/devices/cs_etm ]]
df -PB1 /run | awk 'NR==2 {exit $4<67108864}'
df -Pi /run | awk 'NR==2 {exit $4<1024}'
modules=(coresight coresight_funnel coresight_tmc coresight_etm4x)
hashes=("${coresight_sha:-}" "${funnel_sha:-}" "${tmc_sha:-}" "${etm_sha:-}")
policy=/usr/lib/modprobe.d/uke-coresight-cpu-trace-$expected_release.conf
[[ ${autoload_policy_sha:-} =~ ^[0-9a-f]{64}$ ]]
printf '%s  %s\n' "$autoload_policy_sha" "$policy" | sha256sum --check --strict --quiet
modprobe -c | grep -Fx 'blacklist coresight_etm4x' >/dev/null
restore_inert_framework=no
for i in "${!modules[@]}"; do
    module=${modules[i]}
    [[ ${hashes[i]} =~ ^[0-9a-f]{64}$ ]]
    if [[ -d /sys/module/$module ]]; then
        [[ $module == coresight && $(</sys/module/coresight/refcnt) == 0 &&
           $(</sys/module/coresight/parameters/uke_cpu_trace) == N ]]
        [[ -z $(find /sys/bus/coresight/devices -mindepth 1 -maxdepth 1 -print -quit) ]]
        restore_inert_framework=yes
    fi
    file=$(realpath -e -- "$(modinfo -n "$module")")
    [[ $file == /usr/lib/modules/"$expected_release"/kernel/drivers/hwtracing/coresight/"${module//_/-}".ko.zst ]]
    printf '%s  %s\n' "${hashes[i]}" "$file" | sha256sum --check --strict --quiet
    [[ -n $(modinfo -F signer "$module") ]]
done
clock_counter=/sys/kernel/debug/clk/qdss/clk_prepare_count
before_clock=$(<"$clock_counter")
[[ $before_clock =~ ^[0-9]+$ ]]
work=$(mktemp -d /run/uke-coresight-cpu.XXXXXXXX)
loaded=()
armed_source= armed_sink= child=
cleanup() {
    local capture_status=$? restore_status=0 i
    trap - EXIT
    if [[ -n $armed_source ]]; then printf '0\n' > "$armed_source/enable_source" || restore_status=1; fi
    if [[ -n $armed_sink ]]; then printf '0\n' > "$armed_sink/enable_sink" || restore_status=1; fi
    if [[ -n $child ]]; then kill -TERM "$child" 2>/dev/null || :; wait "$child" 2>/dev/null || :; fi
    for ((i=${#loaded[@]}-1; i>=0; --i)); do rmmod "${loaded[i]}" || restore_status=1; done
    if [[ $restore_inert_framework == yes && ! -d /sys/module/coresight ]]; then
        modprobe coresight >&2 || restore_status=1
    fi
    [[ $(<"$clock_counter") == "$before_clock" ]] || restore_status=1
    [[ ! -e /sys/bus/event_source/devices/cs_etm ]] || restore_status=1
    systemctl --quiet is-active uke-charge-protection.service || restore_status=1
    rm -f -- "$work/go" "$work/ready" "$work/trace" "$work/metadata" || restore_status=1
    rmdir -- "$work" || restore_status=1
    printf 'trace_capture=%s\ntrace_cleanup=%s\n' "$capture_status" "$restore_status" >&2
    (( restore_status == 0 )) || exit "$restore_status"
    exit "$capture_status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' HUP TERM
if [[ $restore_inert_framework == yes ]]; then rmmod coresight; fi
modprobe -n coresight uke_cpu_trace=1 >&2
modprobe coresight uke_cpu_trace=1 >&2
loaded+=(coresight)
[[ $(</sys/module/coresight/parameters/uke_cpu_trace) == Y ]]
for module in "${modules[@]:1}"; do
    modprobe "$module" >&2
    loaded+=("$module")
done
base=/sys/bus/coresight/devices
sink=$base/tmc_etf0
[[ $(readlink -f "$sink") == */10b05000.tmc/tmc_etf0 ]]
[[ -c /dev/tmc_etf0 ]]
[[ -r /sys/bus/event_source/devices/cs_etm/type && -e /sys/bus/event_source/devices/cs_etm/sinks/tmc_etf0 ]]
shopt -s nullglob
sources=("$base"/ete[0-9]*)
[[ ${#sources[@]} == 8 ]]
declare -A sources_by_cpu=()
for entry in "${sources[@]}"; do
    cpu=$(<"$entry/cpu")
    [[ $cpu =~ ^[0-7]$ && ! -v 'sources_by_cpu[$cpu]' ]]
    sources_by_cpu[$cpu]=$entry
done
source=${sources_by_cpu[$expected_cpu]}
for target in "$base"/tmc_etr* "$base"/cti*; do [[ ! -e $target ]] || exit 78; done
mkfifo -m 0600 "$work/go"
taskset -c "$expected_cpu" /usr/bin/bash -c '
    printf "%s\n" "$BASHPID" > "$1/ready"
    read -r token < "$1/go"
    [[ $token == trace ]] || exit 64
    total=0
    for ((i=0; i<300; ++i)); do ((total+=i)); done
    [[ $total == 44850 ]]
' uke-cpu-trace "$work" &
child=$!
for attempt in {1..20}; do [[ ! -s $work/ready ]] || break; sleep .05; done
[[ $(<"$work/ready") == "$child" && $(readlink -f "/proc/$child/exe") == /usr/bin/bash ]]
grep -Eq "^Cpus_allowed_list:[[:space:]]+$expected_cpu$" "/proc/$child/status"
read -r lower upper < <(awk '$2=="r-xp" && $NF=="/usr/bin/bash" {split($1,a,"-"); print a[1],a[2]; exit}' "/proc/$child/maps")
[[ $lower =~ ^[a-f0-9]+$ && $upper =~ ^[a-f0-9]+$ && $((16#$lower)) -lt $((16#$upper)) ]]
comparators=$(<"$source/numcidc")
[[ $comparators =~ ^0x[1-8]$ ]]
# Keep ViewInst started, request context packets and exclude kernel instructions.
trace_mode=48000040
printf '%s\n' "$trace_mode" > "$source/mode"
[[ $(<"$source/mode") == "0x$trace_mode" ]]
printf '0\n' > "$source/ctxid_idx"
printf '%x\n' "$child" > "$source/ctxid_pid"
printf '0 0\n' > "$source/ctxid_masks"
pid=$(<"$source/ctxid_pid")
[[ $pid =~ ^0x[0-9a-f]+$ && $((pid)) -eq $child ]]
[[ $(<"$source/ctxid_masks") == '0 0' ]]
for index in 0 1; do
    printf '%x\n' "$index" > "$source/addr_idx"
    # The fresh comparator defaults to index zero, even on single-comparator ETE.
    context=$(<"$source/addr_context")
    [[ $context =~ ^(0|0x0)$ ]]
    printf 'ctxid\n' > "$source/addr_ctxtype"
    [[ $(<"$source/addr_ctxtype") == ctxid ]]
done
printf '0\n' > "$source/addr_idx"
printf '0x%s 0x%s 0\n' "$lower" "$upper" > "$source/addr_range"
read -r applied_lower applied_upper < "$source/addr_range"
[[ $applied_lower =~ ^0x[0-9a-f]+$ && $applied_upper =~ ^0x[0-9a-f]+$ ]]
[[ $((applied_lower)) -eq $((16#$lower)) && $((applied_upper)) -eq $((16#$upper)) ]]
armed_sink=$sink
printf '1\n' > "$sink/enable_sink"
armed_source=$source
printf '1\n' > "$source/enable_source"
trace_config=$(<"$source/mgmt/trcconfig")
[[ $trace_config =~ ^0x[0-9a-f]+$ && $((trace_config & 0x40)) -eq 0x40 ]]
{
    printf 'trace_cpu=%s\ntrace_boot=%s\n' "$expected_cpu" "$boot_id"
    printf 'trace_pid 0x%x\ntrace_addr_start 0x%s\ntrace_addr_end 0x%s\n' "$child" "$lower" "$upper"
    printf 'trcconfig %s\n' "$trace_config"
    for attr in mgmt/{trctraceid,trcdevarch} trcidr/{trcidr0,trcidr1,trcidr2,trcidr8}; do
        printf '%s %s\n' "${attr##*/}" "$(<"$source/$attr")"
    done
} > "$work/metadata"
timeout 2s /usr/bin/bash -c 'printf "trace\n" > "$1"' uke-cpu-trace "$work/go"
wait "$child"
child=
printf '0\n' > "$source/enable_source"
armed_source=
timeout 3s dd if=/dev/tmc_etf0 of="$work/trace" bs=64K count=4 iflag=fullblock status=none
bytes=$(stat -c '%s' "$work/trace")
[[ $bytes -ge 16 && $bytes -lt 262144 && $((bytes%16)) == 0 ]]
printf '0\n' > "$sink/enable_sink"
armed_sink=
cat "$work/metadata" >&2
printf 'trace_bytes=%s\n' "$bytes" >&2
cat "$work/trace"
