# SPDX-License-Identifier: GPL-2.0-only
# Source from an admitted Uke test with the approved power-supply provider.
# Source this function only inside the already admitted tablet test.
read_discharge_sample() {
    local battery=/sys/class/power_supply/qcom-battmgr-bat
    local input=/sys/class/power_supply/qcom-battmgr-usb
    local start stop ignored watts state online psi available huge compact
    read -r start ignored < /proc/uptime
    [[ $(<"$input/online") == 0 && $(<"$battery/status") == Discharging ]]
    watts=$(timeout 1s cat "$battery/power_now")
    [[ $watts =~ ^-[1-9][0-9]{0,9}$ && $watts -ge -2147483648 ]]
    read -r available huge < <(awk '
        $1=="MemAvailable:" {free=$2}
        $1=="ShmemHugePages:" {huge=$2}
        END {if(free!="" && huge!="") print free,huge; else exit 65}' /proc/meminfo)
    psi=$(awk '$1=="some" {for(i=2;i<=NF;i++) if($i~/^total=/) {sub(/^total=/,"",$i); print $i}}' /proc/pressure/memory)
    compact=$(awk '$1=="compact_stall" {print $2}' /proc/vmstat)
    state=$(<"$battery/status")
    online=$(<"$input/online")
    read -r stop ignored < /proc/uptime
    [[ $state == Discharging && $online == 0 && $psi =~ ^[0-9]+$ && $compact =~ ^[0-9]+$ ]]
    printf 'DISCHARGE_SAMPLE %s %s %s %s %s %s %s\n' "$start" "$stop" "$watts" "$available" "$huge" "$psi" "$compact"
}
