#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Report only aggregate firmware completions. Do not request a new session.
set -euo pipefail
export LC_ALL=C

parse_stats() {
    awk '
        BEGIN {
            split("enable disable add del pause resume", fields)
            for (i=1;i<=6;i++) {
                keys[++n]="twt_fw_" fields[i] "_ok"
                keys[++n]="twt_fw_" fields[i] "_other"
            }
            keys[++n]="twt_fw_malformed"
            for (i=1;i<=n;i++) expected[keys[i]]=1
        }
        $1 ~ /^twt_fw_/ {
            if (NF != 2 || !sub(/:$/,"",$1) || !($1 in expected) || ($1 in values) ||
                $2 !~ /^(0|[1-9][0-9]*)$/ || $2>9007199254740991) {bad=1; next}
            values[$1]=$2
        }
        END {
            if (bad || length(values)!=n) exit 1
            for (i=1;i<=n;i++) printf "%s: %s\n",keys[i],values[keys[i]]
        }'
}

capture() {
    local iface=$1 release=$2 dev index up counters boot
    [[ $iface =~ ^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,14}$ ]]
    [[ $release =~ ^7[.]3[.]8-[1-9][0-9]*-unstable$ && $(uname -r) == "$release" ]]
    [[ $(uname -m) == aarch64 && $(getenforce) == Enforcing && $(systemctl is-system-running) == running ]]
    grep -zxq xiaomi,uke /proc/device-tree/compatible
    grep -zxq qcom,sm7675 /proc/device-tree/compatible
    systemctl is-active --quiet uke-charge-protection.service
    [[ ! -e /run/systemd/shutdown/scheduled ]]
    if pgrep -x 'dnf|dnf5|rpm|fastboot' >/dev/null; then exit 1; fi
    ukectl update status --json | jq -e --arg k "$release" '
        .complete and .running_kernel==$k and .current_slot==.next_boot_slot and
        (.current_slot=="a" or .current_slot=="b") and .pending_slot_switch==false and
        .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel_verified and
        .kernel_approval.accepted_kernel==$k and .kernel_approval.candidate_kernel==null
    ' >/dev/null
    dev=/sys/class/net/$iface
    [[ -d $dev/wireless && $(basename "$(readlink -e "$dev/device/driver")") == ath11k ]]
    read -r index <"$dev/ifindex"
    read -r up _ </proc/uptime
    boot=$(sha256sum < /proc/sys/kernel/random/boot_id | cut -d' ' -f1)
    counters=$(ethtool -S "$iface" | parse_stats)
    [[ $index == "$(<"$dev/ifindex")" ]]
    printf 'uke-twt-v1 %s %s %s %s\n%s\n' "$boot" "$release" "$index" "$up" "$counters"
}

compare() {
    local first last
    first=$(tail -n +2 "$1" | parse_stats)
    last=$(tail -n +2 "$2" | parse_stats)
    {
        head -1 "$1"; echo "$first"
        head -1 "$2"; echo "$last"
    } | awk '
        NR==1 || NR==15 {
            if ($1!="uke-twt-v1" || NF!=5 || $2!~/^[a-f0-9]+$/ || length($2)!=64 ||
                $3!~/^7[.]3[.]8-[1-9][0-9]*-unstable$/ || $4!~/^[1-9][0-9]*$/ ||
                $5!~/^[0-9]+[.][0-9][0-9]$/) exit (bad=1)
            if (NR==1) {boot=$2; k=$3; idx=$4; start=$5}
            else if ("b" $2!="b" boot || k!=$3 || idx!=$4 || start+0>=$5+0) exit (bad=1)
            next
        }
        NR<15 {base[$1]=$2; next}
        {
            if (!($1 in base) || $2+0<base[$1]+0) exit (bad=1)
            key[++n]=$1
            delta[$1]=$2-base[$1]
        }
        END {
            if (bad || n!=13) exit 2
            for (i=1;i<=n;i++) printf "%s %.0f\n",key[i],delta[key[i]]
            if (delta["twt_fw_malformed:"]) exit 1
        }'
}

case "$*" in
    capture\ *) [[ $# == 3 ]]; capture "$2" "$3" ;;
    compare\ *) [[ $# == 3 && -f $2 && -f $3 ]]; compare "$2" "$3" ;;
    parse) [[ $# == 1 ]]; parse_stats ;;
    *) exit 2 ;;
esac
