#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the module service in a split UFS or signed factory guest.
set -Eeuo pipefail
export LC_ALL=C
factory=0
if [[ ${1:-} == --factory ]];then
    # The signed init script omits the split guest's diagnostic copy to
    # /dev/kmsg. Require its verified script and logged early-init action.
    pin=$(bash "$(dirname "$0")/../../boot/android17/penguin/display-firmware.sh" init-hash)
    [[ $pin =~ ^[a-f0-9]{64}$ ]]
    jq -e --arg pin "$pin" '.init_sha256["vendor/etc/init/hw/init.qti.kernel.rc"] == $pin' "$2" >/dev/null
    factory=1
    shift 2
    [[ $1 == vendor.modprobe ]]
fi
[[ $# == 3 ]] || { echo "Usage: $0 [--factory STORAGE_JSON] SERVICE MODULES_LOAD SIGNED_LOG" >&2;exit 2; }
name=$1
shift
[[ $name == vendor.uke-display-modules || $name == vendor.modprobe ]]
[[ $(wc -l <"$1") == 22 ]]
loader=$(tr -d '\r' <"$2" | awk -v name="$name" 'index($0, "started service \047" name "\047 has pid ") {print $NF}')
[[ $loader =~ ^[1-9][0-9]*$ ]]
start="SVC_EXEC service '$name' pid $loader "
finish="Service '$name' (pid $loader) exited with status 0"
if [[ $name == vendor.modprobe ]];then
    system_list=$(dirname "$0")/../../boot/android17/penguin/system.modules
    [[ -f $system_list && $(wc -l <"$system_list") == 3 ]]
    start="started service '$name' has pid $loader"
    finish+=' oneshot service'
else
    finish+=' waiting'
fi
expected() {
    if [[ $name == vendor.modprobe ]];then
        sed 's|^|/system_dlkm/lib/modules/|' "$system_list"
    fi
    sed 's|^|/vendor_dlkm/lib/modules/uke-display/|' "$1"
}
tr -d '\r' <"$2" | awk -v start="$start" -v finish="$finish" -v name="$name" -v factory="$factory" '
    /target=\/vendor_dlkm,type=ext4\)=0: Success$/ { if (state) exit 1;state=1 }
    /target=\/system_dlkm,type=ext4\)=0: Success$/ { if (state>1 || sysmounted++) exit 1 }
    /fuse: init \(API version / { if (state!=2 || fused++) exit 1 }
    /^\[ *[0-9.]+\] \/vendor\/firmware$/ {
        if (factory || state!=1 || firmware++) exit 1
    }
    factory && index($0,"processing action (ro.vendor.qti.load_dlkm.service= && early-init) from (/vendor/etc/init/hw/init.qti.kernel.rc:37)") {
        if (state!=1 || firmware++) exit 1
    }
    index($0,start) {
        if (name=="vendor.modprobe" && (!firmware || !sysmounted)) exit 1
        if (state!=1) exit 1
        if (name!="vendor.modprobe" && !index($0,"context u:r:vendor_modprobe:s0")) exit 1
        state=2
    }
    /init: start_waiting_for_property\("vendor[.]all[.]modules[.]ready", "1"\): already set/ {
        if (state!=3 || ready++) exit 1
    }
    /modprobe: Loaded kernel module / {
        if (state!=2 || !sub(/^.*modprobe: Loaded kernel module /,"")) exit 1
        print
    }
    index($0,finish) { if (state!=2 || (name=="vendor.modprobe" && !fused)) exit 1;state=3 }
    (!factory && /init: SVC_EXEC service .*vdc checkpoint needsCheckpoint/) ||
    (factory && /init: Calling: \/system\/bin\/vdc checkpoint needsCheckpoint$/) {
        if (state!=3 || (name=="vendor.modprobe" && !ready)) exit 1
        state=4
    }
    /firmware_class\/parameters\/path.*failed|avc: +denied.*(vendor_modprobe|firmware_load)/ { exit 1 }
    END { if (state!=4) exit 1 }
' | cmp - <(expected "$1")
echo "PASS $name loaded its Senemos modules in order before the data checkpoint"
