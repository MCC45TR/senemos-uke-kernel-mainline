#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only USB observer rehearsal. No host network, sysfs or USB devices.
set -Eeuo pipefail
umask 077
[[ $# == 1 && $EUID != 0 ]] || { echo "Usage: $0 GEOMETRY_JSON" >&2; exit 2; }
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cp "$(dirname "$0")/android17-penguin-usb.sh" "$work/check"
cp "$1" "$work/geo"
cd "$work"
mkdir -p devices/2-1 bin
# Run the tablet-side controller reads against an isolated directory.
sed -n '/^udc=\/sys\//,/^\[\[ [$]usb_role =~/p' check |
    sed 's|/sys/|./fake/|g' >controller
mkdir -p fake/class/{typec/port0-partner,power_supply/qcom-battmgr-usb,usb_role/a600000.ssusb-role-switch}
echo 1 >fake/class/power_supply/qcom-battmgr-usb/online
check_controller(){
    local usb_role='' usb_state='' gadget=''
    hub='' typec_data='' typec_power=''
    echo "$1" >fake/class/usb_role/a600000.ssusb-role-switch/role
    # shellcheck disable=SC1091
    source ./controller 2>errors
    [[ ! -s errors && $usb_role == "$1" && $usb_state == "$2" && $gadget == "$3" ]]
}
check_controller host unavailable false
check_controller device unavailable false
mkdir -p fake/class/udc/a600000.ssusb
echo acm >fake/class/udc/a600000.ssusb/function
check_controller device unavailable false
echo configured >fake/class/udc/a600000.ssusb/state
check_controller device configured true
check_controller host unavailable false
echo "PASS host role, missing controller and device enumeration"
mkdir -p fake/class/typec/port0 fake/bus/usb/devices
printf '%s\n' '[host] device' >fake/class/typec/port0/data_role
printf '%s\n' 'source [sink]' >fake/class/typec/port0/power_role
tree=fake/devices/platform/soc/a600000.ssusb/xhci-hcd.5.auto/usb1
mkdir -p "$tree/1-1" fake/other/1-2
for entry in "$tree/1-1" fake/other/1-2;do
    ln -s "$(realpath "$entry")" fake/bus/usb/devices/
    echo 09 >"$entry/bDeviceClass"
    echo removable >"$entry/removable"
done
check_controller host unavailable false
[[ $hub == true && $typec_data == host && $typec_power == sink ]]
echo fixed >"$tree/1-1/removable"
check_controller host unavailable false
[[ $hub == false ]]
echo removable >"$tree/1-1/removable"
echo 03 >"$tree/1-1/bDeviceClass"
check_controller host unavailable false
[[ $hub == false ]]
echo 'host [device]' >fake/class/typec/port0/data_role
echo '[source] sink' >fake/class/typec/port0/power_role
check_controller device configured true
[[ $typec_data == device && $typec_power == source && $hub == false ]]
echo "PASS removable hub on the tablet controller and independent Type-C roles"
echo 18d1 >devices/2-1/idVendor;echo d00d >devices/2-1/idProduct;echo uke_test >devices/2-1/serial
cat >ssh <<'EOF'
#!/bin/bash
test "$1" == 'bash -s' || exit 1
cat >/dev/null
jq -c --arg id "$(printf uke_test |sha256sum|cut -d' ' -f1)" --arg omit "$MUT" '
    {id:$id,root:"userdata",kernel:"7.3.9",slot:"a",usb:"configured",reboot:"challenge",
     parameter:"challenge",bootloader_mode:"registered",pmic_keys:"present",
     usb_role:"device",usb_power:true,typec_partner:true,gadget_bound:true,
     typec_data_role:"device",typec_power_role:"sink",removable_hub:false,
     parts:((.partitions+{ssd:32768})|to_entries)}
    | if ($omit=="bootloader_mode" or $omit=="pmic_keys") then del(.[$omit])
      elif $omit=="charge" then .usb="not attached" | .gadget_bound=false
      elif $omit=="hub" then .usb_role="host" | .typec_data_role="host" | .removable_hub=true |
          .gadget_bound=false | .usb="unavailable"
      elif $omit=="conflict" then .typec_data_role="host"
      elif $omit=="disconnected" then .usb="not attached" | .usb_role="none" |
          .usb_power=false | .typec_partner=false | .gadget_bound=false
      else . end' /work/geo
EOF
cat >bin/fastboot <<'EOF'
#!/bin/bash
set -eu
[[ $# == 4 && $1 == -s && $2 == uke_test && $3 == getvar ]] || { echo INVALID >>/tmp/calls;exit 1; }
echo "$4" >>/tmp/calls
case "$4" in
  product) v=uke;;
  is-userspace|slot-unbootable:a) v=no;;
  slot-count) v=2;;
  unlocked|slot-successful:a) v=yes;;
  current-slot) v=a;;
  snapshot-update-status) v=none;;
  *) exit 1;;
esac
if [[ $4 == "$MUT" ]];then v=wrong;fi
if [[ $MUT == changed && $(grep -c '^current-slot' /tmp/calls) == 2 ]];then v=b;fi
if [[ $MUT == duplicate && $4 == product ]];then echo "product: $v";fi
echo "(bootloader) $4: $v"
EOF
chmod 755 bin/fastboot
run_watch() {
  : >calls
  timeout 8 bwrap --unshare-all --die-with-parent --cap-drop ALL --ro-bind /usr /usr \
      --symlink usr/bin /bin --symlink usr/lib64 /lib64 --symlink usr/lib /lib \
      --dev /dev --proc /proc --ro-bind "$PWD" /work \
      --ro-bind "$PWD/devices" /sys/bus/usb/devices --bind "$PWD" /tmp --chdir /work \
      --clearenv --setenv PATH /work/bin:/usr/bin --setenv MUT "$1" \
      /bin/bash /work/check --wait /work/ssh /work/geo >result 2>&1
}
run_watch ok || { cat result;exit 1; }
cat result
[[ $(wc -l <calls) == 9 ]]
head -1 result |jq -e '.link=="enumerated"' >/dev/null
run_watch charge
head -1 result |jq -e '.link=="data-unconfirmed"' >/dev/null
run_watch hub
head -1 result |jq -e '.link=="tablet-host-hub" and .typec_power_role=="sink" and .usb_power' >/dev/null
run_watch conflict
head -1 result |jq -e '.link=="data-unconfirmed"' >/dev/null
run_watch disconnected
head -1 result |jq -e '.link=="no-connection-detected"' >/dev/null
echo "PASS distinguished enumeration, unconfirmed data and disconnection"
for scenario in product current-slot unlocked slot-count is-userspace slot-successful:a slot-unbootable:a snapshot-update-status changed duplicate;do
 if run_watch "$scenario";then exit 1;fi
 grep -Eq 'USB observation stopped: (unexpected|ambiguous)' result
 if grep -q INVALID calls;then exit 1;fi
 echo "PASS rejected $scenario"
done
for missing in bootloader_mode pmic_keys;do
    if run_watch "$missing";then exit 1;fi
    grep -q 'board or partition geometry differs' result
    [[ ! -s calls ]]
    echo "PASS refused missing $missing before USB"
done
cp -r devices/2-1 devices/3-1
if run_watch ambiguous;then exit 1;fi
grep 'ambiguous USB identity' result
[[ ! -s calls ]]
