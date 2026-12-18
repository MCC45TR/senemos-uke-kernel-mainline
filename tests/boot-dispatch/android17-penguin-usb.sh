#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Follow one running Uke from SSH to USB without changing its state.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ ( $# == 3 || $# == 5 ) && ( $1 == --fedora || $1 == --wait ) ]] || {
    echo "Usage: $0 --fedora|--wait SSH_HELPER GEOMETRY_JSON [SPLIT_PLAN PLAN_SHA256]" >&2;exit 2
}
mode=$1
helper=$(realpath -e "$2")
geometry=$(realpath -e "$3")
fail(){ echo "USB observation stopped: $*" >&2;exit 1; }
# Keep the original geometry for Android. After migration, bind the new
# partition sizes and identities to the separately reviewed recovery plan.
expected=
if (( $# == 5 ));then
    [[ -f $4 && ! -L $4 && $5 =~ ^[0-9a-f]{64}$ && $(stat -c%s "$4") -le 4194304 ]] || fail 'invalid plan input'
    plan=$(mktemp)
    trap 'unlink "$plan"' EXIT
    cp -- "$4" "$plan"
    [[ $(sha256sum <"$plan" |cut -c1-64) == "$5" ]] || fail 'split plan digest differs'
    expected=$(jq -ser --slurpfile g "$geometry" '
        def guid: type=="string" and test("^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$") and
            .!="00000000-0000-0000-0000-000000000000";
        def integer: type=="number" and floor==. and .>0;
        select(length==1) | .[0] |
        select(.schema==1 and .format=="ure-multiboot-plan" and .operation=="multiboot.setup" and
            .request.format=="uke-android-fedora-request" and .request.keep_userdata==true and
            .request.action=="setup" and .request.userdata_filesystem=="f2fs" and
            .target_identity.logical_sector_bytes==4096 and .pool.source=="ORIGINAL_USERDATA_ONLY" and
            .pool.original_bytes==$g[0].partitions.userdata and
            .pool.bytes==((.pool.original_bytes/1048576|floor)*1048576) and
            (.pool.offset|integer and .%1048576==0)) |
        .boot_registration as $reg | .new_rows as $rows |
        ["userdata","uke_boot_state","fedora_rescue","esp","linux_boot","linux","linux_swap"] as $order |
        select(($rows|type=="array") and ($rows|map(.label))==[$order[] as $key | $rows[]|select(.label==$key)|.label] and
            all(["label","index","partuuid"][]; . as $key | ($rows|map(.[$key])|unique|length)==($rows|length)) and
            ($reg.super|guid) and all($rows[]; .role==.label and (.partuuid|guid) and .partuuid!=$reg.super and
                (.index|integer) and (.bytes|integer and .%1048576==0) and
                .offset==.start_lba*4096 and .offset+.bytes==(.end_lba+1)*4096 and .attributes==0) and
            any($rows[];.label=="userdata" and .bytes>=68719476736 and .filesystem=="f2fs" and .partuuid==$reg.userdata) and
            any($rows[];.label=="uke_boot_state" and .bytes==4194304 and .filesystem=="raw" and .partuuid==$reg.uke_boot_state) and
            any($rows[];.label=="linux" and .bytes>=42949672960 and .filesystem=="ext4" and .partuuid==$reg.linux) and
            (reduce $rows[] as $r (.pool.offset; if .==$r.offset then .+$r.bytes else error("noncontiguous") end))
                ==.pool.offset+.pool.bytes) |
        "super \($reg.super)", ($rows[] | [.label,.index,.offset,.bytes,.partuuid] | @tsv)
    ' "$plan" |sha256sum |cut -c1-64) || fail 'invalid Android and Fedora split plan'
fi
# Keep the transient identity inside this process. Never print the serial.
snapshot=$(timeout 20 bash "$helper" 'bash -s' <<'FEDORA'
set -Eeuo pipefail
export LC_ALL=C
tr '\0' '\n' </proc/device-tree/compatible |grep -Fx xiaomi,uke >/dev/null
grep -Fxq 'androidboot.bootdevice = "1d84000.ufshc"' /proc/bootconfig
grep -Fxq 'androidboot.verifiedbootstate = "orange"' /proc/bootconfig
serial=$(sed -n 's/^androidboot.serialno = "\([A-Za-z0-9_.-]\{4,64\}\)"$/\1/p' /proc/bootconfig)
[[ $serial =~ ^[[:alnum:]_.-]{4,64}$ ]]
slot=$(tr ' ' '\n' </proc/cmdline |sed -n 's/^androidboot.slot_suffix=_\([ab]\)$/\1/p')
[[ $slot == a || $slot == b ]]
root=$(findmnt -n -o SOURCE /)
[[ $root =~ ^/dev/sd[a-z][0-9]+$ ]]
map=$(lsblk -bnrpo NAME,TYPE,SIZE,PARTLABEL)
role=$(awk -v dev="$root" '$1==dev && $2=="part" {print $4}' <<<"$map")
[[ $role == userdata || $role == linux ]]
layout=
if [[ $role == linux ]];then
    # sysfs start and size use 512-byte units even on a 4 KiB logical unit.
    layout_rows(){
        local disk label node block offset size uuid
        disk=$(dirname "$(readlink -e "/sys/class/block/${root##*/}")")
        [[ $disk == /sys/devices/*/1d84000.ufshc/*/block/sd? && $(<"$disk/queue/logical_block_size") == 4096 ]] || return 1
        for label in super userdata uke_boot_state fedora_rescue esp linux_boot linux linux_swap;do
            node=$(awk -v key="$label" '$2=="part" && $4==key{print $1}' <<<"$map")
            [[ -n $node ]] || continue
            block=$disk/${node##*/}
            [[ $node =~ ^/dev/sd[a-z][0-9]+$ && -b $node && $(readlink -e "/sys/class/block/${node##*/}") == "$block" &&
               $(readlink -e "/dev/disk/by-partlabel/$label") == "$node" ]] || return 1
            uuid=$(lsblk -dnro PARTUUID "$node") || return 1
            [[ $(readlink -e "/dev/disk/by-partuuid/$uuid") == "$node" ]] || return 1
            if [[ $label == super ]];then printf 'super %s\n' "$uuid";continue;fi
            offset=$(<"$block/start")
            size=$(<"$block/size")
            printf '%s\t%s\t%d\t%d\t%s\n' "$label" "$(<"$block/partition")" "$((offset*512))" "$((size*512))" "$uuid"
        done
    }
    layout=$(layout_rows |sha256sum |cut -c1-64)
    [[ $(findmnt -n -o SOURCE /) == "$root" && $(lsblk -bnrpo NAME,TYPE,SIZE,PARTLABEL) == "$map" ]]
fi
# Inspect the live binding and the registered modes. Never read or write
# the NVMEM contents. Two PMICs may have an identically named SDAM.
mode=/sys/bus/platform/drivers/nvmem-reboot-mode/soc:reboot_reason/of_node
pmic=/sys/firmware/devicetree/base/soc/qcom,spmi@c42d000/qcom,pmk8550@0
cell=$pmic/sdam@7100/restart@48
dt_hex(){ od -An -tx1 "$1" |tr -d ' \n'; }
[[ $(readlink -e "$mode") == /sys/firmware/devicetree/base/soc/reboot_reason &&
   $(dt_hex "$mode/mode-bootloader") == 00000002 &&
   $(dt_hex "$cell/reg") == 0000004800000001 &&
   $(dt_hex "$cell/bits") == 0000000100000007 ]]
cmp -s "$cell/phandle" "$mode/nvmem-cells"
tr -d '\0' </sys/class/reboot-mode/nvmem-reboot-mode/reboot_modes |grep -w bootloader >/dev/null
found=0
for path in /sys/bus/nvmem/devices/*/of_node;do
    if [[ $(readlink -e "$path") == "$pmic/sdam@7100" ]];then found=$((found+1));fi
done
[[ $found == 1 ]]
for name in pmic_resin pmic_pwrkey;do
    grep -Fx "$name" /sys/class/input/input*/name >/dev/null
done
auth(){
    busctl call org.freedesktop.login1 /org/freedesktop/login1 org.freedesktop.login1.Manager "$1" |
        sed -n 's/^s "\([a-z]*\)"$/\1/p'
}
# A running Fedora desktop can leave the gadget unbound even when a
# cable is plugged in. Report independent Type-C and power observations.
udc=/sys/class/udc/a600000.ssusb
role_path=/sys/class/usb_role/a600000.ssusb-role-switch/role
typec_role(){
    local file=$1 selected
    if [[ ! -r $file ]];then echo unknown;return;fi
    selected=$(<"$file")
    case "$selected" in
        '[host] device'|host) echo host;;
        'host [device]'|device) echo device;;
        '[source] sink'|source) echo source;;
        'source [sink]'|sink) echo sink;;
        *) echo unknown;;
    esac
}
host_hub(){
    local item path controller
    controller=$(readlink -e /sys/devices/platform/soc/a600000.ssusb) || { echo false;return; }
    for item in /sys/bus/usb/devices/*-*;do
        [[ -r $item/bDeviceClass && -r $item/removable ]] || continue
        path=$(readlink -e "$item") || continue
        [[ $path == "$controller"/xhci-hcd.*/usb*/* ]] || continue
        if [[ $(<"$item/bDeviceClass") == 09 && $(<"$item/removable") == removable ]];then
            echo true
            return
        fi
    done
    echo false
}
usb_role=$(cat "$role_path")
usb_power=$(cat /sys/class/power_supply/qcom-battmgr-usb/online)
typec_data=$(typec_role /sys/class/typec/port0/data_role)
typec_power=$(typec_role /sys/class/typec/port0/power_role)
hub=false
if [[ $usb_role == host ]];then hub=$(host_hub);fi
partner=false
if [[ -d /sys/class/typec/port0-partner ]];then partner=true;fi
gadget=false
# Host mode normally unregisters the device controller. Do not report
# stale gadget attributes or infer a working PC connection from power.
usb_state=unavailable
if [[ $usb_role != host && -r $udc/function && -r $udc/state ]];then
    function_name=$(cat "$udc/function")
    usb_state=$(cat "$udc/state")
    [[ -n $usb_state ]]
    if [[ -n $function_name ]];then gadget=true;fi
fi
[[ $(cat "$role_path") == "$usb_role" &&
   $(typec_role /sys/class/typec/port0/data_role) == "$typec_data" &&
   $(typec_role /sys/class/typec/port0/power_role) == "$typec_power" ]]
if [[ $usb_role == host ]];then [[ $(host_hub) == "$hub" ]];fi
[[ $usb_role =~ ^(none|host|device)$ && $usb_power =~ ^[01]$ ]]
jq -cn --arg id "$(printf %s "$serial"|sha256sum|cut -d' ' -f1)" \
    --arg slot "$slot" --arg role "$role" --arg layout "$layout" --arg kernel "$(uname -r)" \
    --arg usb "$usb_state" --arg role_usb "$usb_role" \
    --arg data_role "$typec_data" --arg power_role "$typec_power" --argjson hub "$hub" \
    --argjson power "$usb_power" --argjson partner "$partner" --argjson gadget "$gadget" \
    --arg reboot "$(auth CanReboot)" --arg parameter "$(auth CanRebootParameter)" \
    --arg parts "$(awk '$2=="part" && NF==4 {print $4,$3}' <<<"$map")" \
    '{id:$id,slot:$slot,root:$role,layout:$layout,kernel:$kernel,usb:$usb,reboot:$reboot,parameter:$parameter,
      bootloader_mode:"registered",pmic_keys:"present",usb_role:$role_usb,
      typec_data_role:$data_role,typec_power_role:$power_role,removable_hub:$hub,
      usb_power:($power==1),typec_partner:$partner,gadget_bound:$gadget,
      parts:($parts|split("\n")|map(split(" ")|{key:.[0],value:(.[1]|tonumber)}))}'
FEDORA
) || fail 'could not verify the running Fedora device'
jq -se --slurpfile g "$geometry" --arg expected "$expected" '
    select(length==1) | .[0] |
    (.parts|from_entries) as $actual |
    ($g|length)==1 and $g[0].product=="uke" and
    ($g[0].partitions|keys)==(["misc","metadata","super","userdata",
        (("boot","dtbo","init_boot","recovery","vbmeta","vbmeta_system","vendor_boot") + ("_a","_b"))]|sort) and
    (.id|test("^[a-f0-9]{64}$")) and (.slot=="a" or .slot=="b") and
    .bootloader_mode=="registered" and .pmic_keys=="present" and
    (.parts|group_by(.key)|all(length==1)) and
    $actual.ssd==32768 and $actual.super==11274289152 and
    ($g[0].partitions|del(.userdata)|to_entries|all(.value==$actual[.key])) and
    (if $expected=="" then .root=="userdata" and $actual.userdata==$g[0].partitions.userdata and
        ($actual|has("linux") or has("uke_boot_state")|not)
     else .root=="linux" and .layout==$expected and $actual.uke_boot_state==4194304 and
        $actual.linux>=42949672960 and $actual.userdata>=68719476736 and $actual.userdata<$g[0].partitions.userdata end)' <<<"$snapshot" >/dev/null ||
    fail 'board or partition geometry differs'
jq -c '{kernel,slot,root,usb,usb_role,usb_power,typec_partner,gadget_bound,
    typec_data_role,typec_power_role,removable_hub,
    link:(if .usb_role=="host" and .typec_data_role=="host" and .removable_hub
          then "tablet-host-hub"
          elif .usb_role=="device" and .typec_data_role!="host" and .typec_partner and .gadget_bound and .usb=="configured"
          then "enumerated"
          elif .usb_role=="none" and .typec_partner==false and .usb_power==false and .usb=="not attached"
          then "no-connection-detected"
          else "data-unconfirmed" end),
    reboot,parameter,bootloader_mode,pmic_keys,
    geometry:"matched",operation:"observe-only"}' <<<"$snapshot"
if [[ $(jq -r .root <<<"$snapshot") == userdata ]];then
    echo 'Fedora owns userdata. Do not flash or format.' >&2
fi
[[ $mode == --wait ]] || exit 0
id=$(jq -r .id <<<"$snapshot")
slot=$(jq -r .slot <<<"$snapshot")
# Match the Android boot identity, including after USB re-enumeration.
select_device(){
    local port serial
    local -a matches=()
    for port in /sys/bus/usb/devices/*;do
        [[ -r $port/idVendor && -r $port/idProduct && -r $port/serial &&
           $(<"$port/idVendor") == 18d1 && $(<"$port/idProduct") == d00d ]] || continue
        serial=$(<"$port/serial")
        [[ $serial =~ ^[[:alnum:]_.-]{4,64}$ &&
           $(printf %s "$serial"|sha256sum|cut -d' ' -f1) == "$id" ]] || continue
        matches+=("$port")
    done
    (( ${#matches[@]} <= 1 )) || fail 'ambiguous USB identity'
    (( ${#matches[@]} == 1 )) || return 1
    usb=${matches[0]}
}
deadline=$((SECONDS+180))
until select_device;do
    (( SECONDS < deadline )) || fail 'no matching Fastboot endpoint within 180 seconds'
    sleep 1
done
bound=$usb
serial=$(<"$bound/serial")
[[ $(printf %s "$serial"|sha256sum|cut -d' ' -f1) == "$id" ]] || fail 'USB identity changed'
check(){
    local response value
    select_device && [[ $usb == "$bound" ]] || fail 'USB endpoint changed'
    response=$(timeout -k 2 8 fastboot -s "$serial" getvar "$1" 2>&1) || fail "cannot read $1"
    value=$(tr -d '\r' <<<"$response"|awk -v key="$1:" '
        {sub(/^\(bootloader\) /,"")}
        $1==key {if (NF!=2 || n++) exit 1; print $2}
        END {if (n!=1) exit 1}') || fail "ambiguous $1"
    [[ $value == "$2" ]] || fail "unexpected $1"
}
check product uke
check is-userspace no
check unlocked yes
check slot-count 2
check current-slot "$slot"
check snapshot-update-status none
check "slot-successful:$slot" yes
check "slot-unbootable:$slot" no
check current-slot "$slot"
select_device && [[ $usb == "$bound" ]] || fail 'USB endpoint disappeared'
echo "PASS Uke bootloader Fastboot on port ${bound##*/}, slot $slot. Read-only observation."
