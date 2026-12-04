#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C
shopt -s nullglob

usage() {
    cat >&2 <<'USAGE'
Usage:
  uke-physical-regression.sh capture > before.json
  uke-physical-regression.sh capture > after.json
  uke-physical-regression.sh capture wifi > after-wifi.json
  uke-physical-regression.sh compare boot|sleep|touch|audio|display|dock|wifi-recovery before.json after.json

Capture reads live signals on Xiaomi Uke as root. Make the physical transition
between captures. For touch, tap the panel. For audio, capture twice during
continuous playback. For display, switch the active output. For dock,
capture detached, then with external DP active and a dock USB device present.
For boot and sleep, use the normal device controls. In wifi mode also record
WCN6750 events and probe the current WLAN gateway. Capture wifi twice to check
recovery after a naturally occurring firmware crash.

Compare exits 0 when the requested transition is observed, 1 when evidence is
incomplete, and 2 for invalid usage or reports. Audio measures ALSA progress.
Display and dock measure kernel state. Keep the JSON in private test records.
USAGE
    exit 2
}

array() {
    jq -s '.'
}

read_touch() {
    local path sample
    for path in /sys/bus/spi/devices/*/input_stats; do
        sample=$(cat "$path") || continue
        jq -cn --arg sample "$sample" '$sample |
            [scan("([a-z_]+)=([0-9]+)(?:[[:space:]]|$)")] |
            map({key: .[0], value: (.[1] | tonumber)}) | from_entries |
            {packets, errors, io_errors, recoveries, fault, ready}'
    done | array
}

read_playback() {
    local path sample position
    for path in /proc/asound/card*/pcm*p/sub*/status; do
        sample=$(cat "$path") || continue
        position=$(awk '$1 == "hw_ptr" && $3 ~ /^[0-9]+$/ {print $3}' <<<"$sample")
        jq -cn --arg name "${path#/proc/asound/}" --arg ptr "$position" \
            --arg state "$(awk '$1 == "state:" {print $2}' <<<"$sample")" '
            {name: $name, running: ($state == "RUNNING"),
             hw_ptr: ($ptr | if length == 0 then null else tonumber end)}'
    done | array
}

read_displays() {
    local path status enabled
    for path in /sys/class/drm/card*-*; do
        [[ -r $path/status && -r $path/enabled && $path != *-Writeback-* ]] || continue
        status=$(cat "$path/status") || continue
        enabled=$(cat "$path/enabled") || continue
        jq -cn --arg name "${path##*/}" --arg status "$status" --arg enabled "$enabled" '
            {name: ($name | sub("^card[0-9]+-"; "")),
             connected: ($status == "connected"), active: ($enabled == "enabled")}'
    done | array | jq 'sort_by(.name)'
}

read_removable_usb() {
    local path
    for path in /sys/bus/usb/devices/*/removable; do
        if [[ $(cat "$path") == removable ]]; then printf '1\n'; fi
    done | awk 'END {print NR+0}'
}

read_wifi() {
    local events state gateway reach=false
    events=$(journalctl -k -b --no-pager -n 150 -o json --grep='(?i)wcn6750.*(firmware crashed|firmware down|firmware ready|firmware init done)|wpss.*(crash|fatal)|crash detected in .*wpss' |
        jq -s 'map({message: .MESSAGE, at: (.__MONOTONIC_TIMESTAMP | tonumber)}) | sort_by(.at) |
           {fault: ([.[] | select(.message | test("firmware crashed|firmware down|crash detected|fatal"; "i")) | .at] | last),
            ready: ([.[] | select(.message | contains("firmware ready")) | .at] | last),
            initialized: ([.[] | select(.message | contains("firmware init done")) | .at] | last)}')
    state=$(nmcli -g GENERAL.STATE device show wlan0 2>/dev/null || :)
    gateway=$(ip -4 -o route show default dev wlan0 | awk '$2 == "via" {print $3; exit}')
    if [[ $state == 100* && -n $gateway ]] && ping -n -q -I wlan0 -c 2 -W 1 -w 3 "$gateway" >/dev/null; then
        reach=true
    fi
    jq -cn --argjson events "$events" --argjson reach "$reach" '$events + {gateway_reachable: $reach}'
}

capture() {
    local status boot suspend_count touch playback displays usb wifi=null
    grep -zxq xiaomi,uke /proc/device-tree/compatible || {
        printf 'Capture requires Xiaomi Uke.\n' >&2
        return 2
    }
    status=$(ukectl update status --json)
    boot=$(sha256sum </proc/sys/kernel/random/boot_id)
    suspend_count=$(cat /sys/power/suspend_stats/success 2>/dev/null || :)
    touch=$(read_touch)
    playback=$(read_playback)
    displays=$(read_displays)
    usb=$(read_removable_usb)
    if [[ ${1:-} == wifi ]]; then wifi=$(read_wifi); fi
    jq -n --arg boot "${boot%% *}" --arg kernel "$(uname -r)" \
        --argjson uptime "$(cut -d' ' -f1 </proc/uptime)" --arg suspend "$suspend_count" \
        --argjson status "$status" --argjson touch "$touch" --argjson playback "$playback" \
        --argjson displays "$displays" --argjson usb "$usb" --argjson wifi "$wifi" '
        {schema_version: 1, board: "xiaomi,uke", boot: $boot, kernel: $kernel,
         uptime_seconds: $uptime,
         approved: ($status.kernel_approval.running_kernel_approved // false),
         pending_slot_switch: ($status.pending_slot_switch == true),
         suspend_success: ($suspend | if test("^[0-9]+$") then tonumber else null end),
         touch: $touch, playback: $playback, displays: $displays, removable_usb: $usb, wifi: $wifi}'
}

compare() {
    local scenario=$1 result
    case "$scenario" in boot|sleep|touch|audio|display|dock|wifi-recovery) ;; *) usage ;; esac
    result=$(jq -en --arg scenario "$scenario" --slurpfile before "$2" --slurpfile after "$3" '
        def event_time: . == null or (type == "number" and . >= 0);
        def valid:
            .schema_version == 1 and .board == "xiaomi,uke" and
            (.boot | type == "string" and test("^[a-f0-9]{64}$")) and
            (.kernel | type == "string" and length > 0) and
            (.uptime_seconds | type == "number" and . >= 0) and
            (.approved | type == "boolean") and (.pending_slot_switch | type == "boolean") and
            (.suspend_success | . == null or (type == "number" and . >= 0)) and
            (.touch | type == "array") and (.playback | type == "array") and
            (.displays | type == "array") and (.removable_usb | type == "number" and . >= 0) and
            (.wifi | . == null or (type == "object" and
                (.fault | event_time) and (.ready | event_time) and (.initialized | event_time) and
                (.gateway_reachable | type == "boolean")));
        def check($name; $condition): {name: $name, passed: ($condition == true)};
        def active_dp: any(.displays[]; (.name | startswith("DP-")) and .connected and .active);
        if ($before | length) != 1 or ($after | length) != 1 or
            ([$before[0], $after[0]] | all(valid) | not) then error("Invalid capture")
        else $before[0] as $a | $after[0] as $b |
            [$a, $b] as $samples |
            [
                check("approved kernel"; $b.approved and ($b.pending_slot_switch | not)),
                if $scenario == "boot" then
                    check("different boot sessions"; $a.boot != $b.boot)
                else
                    check("ordered samples from the same boot";
                          $a.boot == $b.boot and $a.kernel == $b.kernel and
                          $a.uptime_seconds < $b.uptime_seconds)
                end,
                if $scenario == "sleep" then
                    check("completed suspend and resume";
                          $a.suspend_success != null and $b.suspend_success != null and
                          $b.suspend_success > $a.suspend_success)
                elif $scenario == "touch" then
                    check("ready touchscreen with new packets and no new errors";
                          ($samples | all((.touch | length) == 1 and .touch[0].ready == 1)) and
                          $b.touch[0].packets > $a.touch[0].packets and $b.touch[0].fault == 0 and
                          all(["errors", "io_errors", "recoveries"][]; . as $key |
                              $a.touch[0][$key] != null and
                              $a.touch[0][$key] == $b.touch[0][$key]))
                elif $scenario == "audio" then
                    check("hardware playback cursor advanced";
                          any($a.playback[]; . as $pcm |
                              $pcm.running and ($pcm.hw_ptr | type == "number") and
                              any($b.playback[]; .name == $pcm.name and .running and
                                  (.hw_ptr | type == "number") and .hw_ptr != $pcm.hw_ptr)))
                elif $scenario == "display" then
                    check("active display outputs changed";
                          ($a.displays | map(select(.active) | .name)) !=
                          ($b.displays | map(select(.active) | .name)) and
                          any($b.displays[]; .connected and .active))
                elif $scenario == "wifi-recovery" then
                    check("new WCN6750 crash or firmware down event";
                          $a.wifi != null and $b.wifi.fault != null and
                          ($a.wifi.fault == null or $b.wifi.fault > $a.wifi.fault)),
                    check("firmware ready and initialized after the event";
                          $b.wifi.fault != null and $b.wifi.ready > $b.wifi.fault and
                          $b.wifi.initialized > $b.wifi.ready),
                    check("NetworkManager connected and gateway reachable over WLAN";
                          $b.wifi.gateway_reachable)
                elif $scenario == "dock" then
                    check("external display activated";
                          ($a | active_dp | not) and ($b | active_dp)),
                    check("removable USB device added"; $b.removable_usb > $a.removable_usb)
                else
                    check("display connectors enumerated"; ($b.displays | length) > 0),
                    check("native touch controller enumerated"; ($b.touch | length) == 1)
                end
            ] | {schema_version: 1, scenario: $scenario, checks: ., passed: all(.[]; .passed)}
        end
    ') || return 2
    printf '%s\n' "$result"
    jq -e '.passed' >/dev/null <<<"$result"
}

case "${1:-}" in
    capture)
        if [[ $# != 1 && ( $# != 2 || $2 != wifi ) ]]; then usage; fi
        capture "${2:-}"
        ;;
    compare) [[ $# == 4 ]] || usage; compare "$2" "$3" "$4" ;;
    *) usage ;;
esac
