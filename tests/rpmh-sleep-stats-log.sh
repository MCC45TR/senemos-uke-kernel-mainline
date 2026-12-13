#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Take an on-demand snapshot of the Uke RPMh sleep and subsystem counters.
set -euo pipefail

usage() {
    printf 'Usage: %s ssh [options] user@uke sudo -n\n' "$0" >&2
    printf '       %s --compare BEFORE AFTER ARCH_TIMER_HZ\n' "$0" >&2
    exit 2
}

if [[ ${1:-} == --compare ]]; then
    [[ $# == 4 && -f $2 && -f $3 && $4 =~ ^[1-9][0-9]{0,8}$ ]] || usage
    # Compare on the host, preserving all 64 bits of the firmware counters.
    LC_ALL=C gawk -M -F '\t' -v hz="$4" '
        function fail(message) {
            print message > "/dev/stderr"
            invalid = 1
            exit 1
        }
        function centiseconds(value) {
            if (value !~ /^[0-9]+[.][0-9]{2}$/) fail("Invalid uptime.")
            sub(/[.]/, "", value)
            return value + 0
        }
        function uint(value, maximum) {
            return value ~ /^(0|[1-9][0-9]{0,19})$/ && value + 0 <= maximum
        }
        BEGIN {
            if (18446744073709551615 - 18446744073709551614 != 1)
                fail("GNU awk arbitrary precision is required.")
        }
        FNR == 1 && /^# Linux [[:alnum:]_.+-]+$/ { kernel[ARGIND] = $0; next }
        FNR == 2 && $1 == "# Boot" && NF == 2 &&
            $2 ~ /^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/ { boot[ARGIND] = $2; next }
        FNR == 3 && $1 == "# Start uptime (s)" && NF == 2 { start[ARGIND] = centiseconds($2); next }
        FNR == 4 && $0 == "record\tstatus\tcount\tlast_entered_ticks\tlast_exited_ticks\taccumulated_ticks" { next }
        FNR > 4 && $1 == "# End uptime (s)" && NF == 2 && !(ARGIND in finish) {
            finish[ARGIND] = centiseconds($2)
            next
        }
        FNR > 4 && !(ARGIND in finish) && NF == 6 && $1 ~ /^[a-z0-9_]+$/ && !((ARGIND, $1) in status) {
            if ($2 == "present") {
                if (!uint($3, 4294967295)) fail("Invalid sleep count for " $1 ".")
                for (i = 4; i <= 6; i++)
                    if (!uint($i, 18446744073709551615)) fail("Invalid timer value for " $1 ".")
                count[ARGIND, $1] = $3 + 0
                entered[ARGIND, $1] = $4 + 0
                exited[ARGIND, $1] = $5 + 0
                ticks[ARGIND, $1] = $6 + 0
                present[ARGIND]++
            } else if ($2 != "unavailable" || $3 $4 $5 $6 != "") {
                fail("Invalid availability for " $1 ".")
            }
            status[ARGIND, $1] = $2
            if (ARGIND == 1) names[++records] = $1
            else if (!((1, $1) in status)) fail("Snapshot introduced record " $1 ".")
            next
        }
        { fail("Invalid RPMh snapshot at " FILENAME ":" FNR ".") }
        END {
            if (invalid) exit 1
            if (!present[1] || !present[2] || !(1 in finish) || !(2 in finish) ||
                kernel[1] != kernel[2] || boot[1] != boot[2] ||
                start[1] > finish[1] || start[2] > finish[2] || finish[1] >= start[2])
                fail("Expected two complete, ordered snapshots from the same boot.")
            for (i = 1; i <= records; i++)
                if (!((2, names[i]) in status)) fail("Snapshot omitted record " names[i] ".")
            # /proc/uptime is truncated to centiseconds. Bound elapsed time
            # using the earliest and latest possible read in each snapshot.
            low = start[2] - finish[1] - 1
            high = finish[2] - start[1] + 1
            printf "# Elapsed range %.2f to %.2f seconds at %d Hz\n", low / 100, high / 100, hz
            print "record\tstatus\tcount_delta\taccumulated_ticks_delta"
            for (i = 1; i <= records; i++) {
                name = names[i]
                if (status[1, name] != status[2, name]) {
                    printf "%s\tavailability-changed\t\t\n", name
                    continue
                }
                if (status[1, name] == "unavailable") {
                    printf "%s\tunavailable\t\t\n", name
                    continue
                }
                events = count[2, name] - count[1, name]
                delta = ticks[2, name] - ticks[1, name]
                ongoing = !events && entered[2, name] > exited[2, name] &&
                    entered[2, name] == entered[1, name] && exited[2, name] == exited[1, name]
                if (events < 0 || delta < 0 || entered[2, name] < entered[1, name] || exited[2, name] < exited[1, name])
                    result = "counter-regressed"
                else if (delta * 100 > high * hz || (ongoing && delta * 100 < low * hz))
                    result = "outside-window"
                else
                    result = ongoing ? "tracks-timer" : "within-window"
                printf "%s\t%s\t%d\t%d\n", name, result, events, delta
            }
        }
    ' /dev/fd/3 /dev/fd/4 3<"$2" 4<"$3"
    exit
fi

(( $# > 0 )) || usage

"$@" 'bash -s' <<'REMOTE'
set -euo pipefail
export LC_ALL=C

fail() { printf '%s\n' "$1" >&2; exit 1; }

dt=/sys/firmware/devicetree/base
device=/sys/bus/platform/devices/c3f0000.sram
records=/sys/kernel/debug/qcom_stats
tr '\0' '\n' < "$dt/compatible" | grep -Fx xiaomi,uke >/dev/null || fail 'Expected xiaomi,uke.'
tr '\0' '\n' < "$device/of_node/compatible" | grep -Fx qcom,rpmh-stats-v4 >/dev/null ||
    fail 'Expected the RPMh v4 platform device.'
[[ -L $device/driver && $(basename "$(realpath "$device/driver")") == qcom_stats ]] ||
    fail 'RPMh v4 statistics driver is unbound.'
[[ -d $records && -x $records ]] || fail 'Root access to qcom_stats debugfs is required.'
mapfile -d '' -t subsystems < "$device/of_node/ss-name"
(( ${#subsystems[@]} )) || fail 'The device tree declares no SMEM subsystems.'

parse_record() {
    awk -F ': ' '
        $2 !~ /^(0|[1-9][0-9]*)$/ || NF != 2 { invalid = 1; next }
        { value[$1] = $2 }
        END {
            if (invalid || NR != 4 || !("Count" in value) || !("Last Entered At" in value) ||
                !("Last Exited At" in value) || !("Accumulated Duration" in value)) exit 1
            printf "%s\t%s\t%s\t%s\n", value["Count"], value["Last Entered At"],
                value["Last Exited At"], value["Accumulated Duration"]
        }
    ' <<< "$1"
}

read_record() {
    local name=$1 data counters
    [[ $name =~ ^[a-z0-9_]+$ ]] || fail 'Invalid RPMh record name.'
    [[ -r $records/$name ]] || fail "Missing RPMh file $name."
    data=$(cat "$records/$name") || fail "Could not read RPMh file $name."
    if [[ ! $data ]]; then
        printf '%s\tunavailable\t\t\t\t\n' "$name"
        return
    fi
    counters=$(parse_record "$data") || fail "Malformed RPMh record $name."
    printf '%s\tpresent\t%s\n' "$name" "$counters"
    readable=$((readable + 1))
}

boot=$(< /proc/sys/kernel/random/boot_id)
read -r start _ </proc/uptime
readable=0
printf '# Linux %s\n' "$(uname -r)"
printf '# Boot\t%s\n# Start uptime (s)\t%s\n' "$boot" "$start"
printf 'record\tstatus\tcount\tlast_entered_ticks\tlast_exited_ticks\taccumulated_ticks\n'
for name in aosd cxsd ddr; do
    if [[ -e $records/$name ]]; then read_record "$name"; fi
done
for name in "${subsystems[@]}"; do
    read_record "$name"
done
(( readable )) || fail 'No RPMh counter records were readable.'
read -r finish _ </proc/uptime
[[ $boot == "$(< /proc/sys/kernel/random/boot_id)" ]] || fail 'Boot changed during the probe.'
printf '# End uptime (s)\t%s\n' "$finish"
REMOTE
