#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Capture on Uke before and after a normal transition. Compare on the host.
# CPU state time is per CPU. Never sum it as cluster wall time. RPMh and SMEM
# report raw ticks. No progress alone cannot establish the cause of a wake.
set -euo pipefail
export LC_ALL=C
shopt -s nullglob

counters() {
    local d f name count time stats cpu id
    for d in /sys/devices/system/cpu/cpu[0-9]*/cpuidle/state[0-9]*; do
        cpu=${d#*/cpu/cpu}
        id=${cpu##*/state}
        cpu=${cpu%%/*}
        read -r name <"$d/name" || return 1
        read -r count <"$d/usage" || return 1
        read -r time <"$d/time" || return 1
        printf 'cpu%s.%s.%s\t%s\t%s\n' "$cpu" "$id" "$name" "$count" "$time"
    done
    # Only pre-existing read-only statistics. Never read drvs_ddr_votes.
    for name in aosd cxsd adsp cdsp wpss; do
        f=/sys/kernel/debug/qcom_stats/$name
        if [[ -r $f ]] && stats=$(cat "$f"); then
            if [[ -n $stats ]]; then
                awk -v key="$name" '
                    $1=="Count:" && NF==2 {n++;count=$2}
                    $1=="Accumulated" && $2=="Duration:" && NF==3 {a++;time=$3}
                    END {
                        if (n!=1 || a!=1) exit 1
                        printf "%s\t%s\t%s\n",key,count,time
                    }' <<<"$stats" || return 1
                continue
            fi
        fi
        printf '%s\t-\t-\n' "$name"
    done
}

capture() {
    local boot status start attempts fails rows
    [[ $EUID == 0 && $(uname -m) == aarch64 ]]
    grep -zxq xiaomi,uke /proc/device-tree/compatible
    grep -zxq qcom,sm7675 /proc/device-tree/compatible
    status=$(ukectl update status --json)
    jq -e --arg k "$(uname -r)" '
        .complete and .running_kernel==$k and .current_slot==.next_boot_slot and
        (.current_slot=="a" or .current_slot=="b") and .pending_slot_switch==false and
        .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel_verified and
        .kernel_approval.accepted_kernel==$k and .kernel_approval.candidate_kernel==null
    ' >/dev/null <<<"$status"
    boot=$(sha256sum </proc/sys/kernel/random/boot_id)
    read -r start _ </proc/uptime
    read -r attempts </sys/power/suspend_stats/success
    read -r fails </sys/power/suspend_stats/fail
    rows=$(counters)
    [[ $attempts == "$(< /sys/power/suspend_stats/success)" ]]
    [[ $fails == "$(< /sys/power/suspend_stats/fail)" ]]
    printf 'uke-v1\t%s\t%s\t%s\t%s\t%s\n%s\n' "${boot%% *}" "$(uname -r)" \
        "$start" "$attempts" "$fails" "$rows"
}

case ${1:-} in
    capture) [[ $# == 1 ]]; capture ;;
    compare)
        [[ $# == 4 && ( $2 == interval || $2 == suspend ) && -s $3 && -s $4 ]]
        exec awk -v mode="$2" -f "$(dirname "$0")/residency.awk" \
            "$(realpath -e "$3")" "$(realpath -e "$4")" ;;
    *) echo 'Use capture or compare interval|suspend BEFORE AFTER' >&2; exit 2 ;;
esac
