# SPDX-License-Identifier: GPL-2.0-only
# Source from an admitted Uke test with the approved power-supply provider.
# Source this function only inside the already admitted tablet test.
read_discharge_sample() {
    local battery=/sys/class/power_supply/qcom-battmgr-bat
    local input=/sys/class/power_supply/qcom-battmgr-usb
    local start stop ignored watts state online psi available huge compact
    read -r start ignored < /proc/uptime || return
    [[ $(<"$input/online") == 0 && $(<"$battery/status") == Discharging ]] || return
    watts=$(timeout 1s cat "$battery/power_now") || return
    [[ $watts =~ ^-[1-9][0-9]{0,9}$ && $watts -ge -2147483648 ]] || return
    read -r available huge < <(awk '
        $1=="MemAvailable:" {free=$2}
        $1=="ShmemHugePages:" {huge=$2}
        END {if(free!="" && huge!="") print free,huge; else exit 65}' /proc/meminfo) || return
    psi=$(awk '$1=="some" {for(i=2;i<=NF;i++) if($i~/^total=/) {sub(/^total=/,"",$i); print $i}}' /proc/pressure/memory) || return
    compact=$(awk '$1=="compact_stall" {print $2}' /proc/vmstat) || return
    state=$(<"$battery/status") || return
    online=$(<"$input/online") || return
    read -r stop ignored < /proc/uptime || return
    [[ $state == Discharging && $online == 0 && $psi =~ ^[0-9]+$ && $compact =~ ^[0-9]+$ ]] || return
    printf 'DISCHARGE_SAMPLE %s %s %s %s %s %s %s\n' "$start" "$stop" "$watts" "$available" "$huge" "$psi" "$compact"
}

# Place the read bounds on the same trace clock as DRM delivery.
trace_discharge_sample() {
    [[ $# == 2 ]] || return 64
    local marker=$1 sample_id=$2 sample
    [[ $sample_id =~ ^[1-9][0-9]*$ ]] || return 64
    printf 'uke_discharge start %s\n' "$sample_id" > "$marker" || return
    sample=$(read_discharge_sample) || return
    printf 'uke_discharge end %s %s\n' "$sample_id" "$sample" > "$marker"
}
