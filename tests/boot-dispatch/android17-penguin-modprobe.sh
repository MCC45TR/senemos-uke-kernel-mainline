#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the module service in a split UFS guest's console log.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 SERVICE MODULES_LOAD SIGNED_LOG" >&2;exit 2; }
name=$1
shift
[[ $name == vendor.uke-display-modules || $name == vendor.modprobe ]]
[[ $(wc -l <"$1") == 22 ]]
loader=$(tr -d '\r' <"$2" | awk -v name="$name" 'index($0, "started service \047" name "\047 has pid ") {print $NF}')
[[ $loader =~ ^[1-9][0-9]*$ ]]
start="SVC_EXEC service '$name' pid $loader "
finish="Service '$name' (pid $loader) exited with status 0"
if [[ $name == vendor.modprobe ]];then
    start="started service '$name' has pid $loader"
    finish+=' oneshot service'
else
    finish+=' waiting'
fi
tr -d '\r' <"$2" | awk -v start="$start" -v finish="$finish" -v name="$name" '
    /target=\/vendor_dlkm,type=ext4\)=0: Success$/ { if (state) exit 1;state=1 }
    /^\[ *[0-9.]+\] \/vendor\/firmware$/ {
        if (state!=1 || firmware++) exit 1
    }
    index($0,start) {
        if (name=="vendor.modprobe" && !firmware) exit 1
        if (state!=1) exit 1
        if (name!="vendor.modprobe" && !index($0,"context u:r:vendor_modprobe:s0")) exit 1
        state=2
    }
    /init: start_waiting_for_property\("vendor[.]all[.]modules[.]ready", "1"\): already set/ {
        if (state!=3 || ready++) exit 1
    }
    /modprobe: Loaded kernel module / {
        if (state!=2 || !sub(/^.*modprobe: Loaded kernel module \/vendor_dlkm\/lib\/modules\/uke-display\//,"")) exit 1
        print
    }
    index($0,finish) { if (state!=2) exit 1;state=3 }
    /init: SVC_EXEC service .*vdc checkpoint needsCheckpoint/ { if (state!=3 || (name=="vendor.modprobe" && !ready)) exit 1;state=4 }
    /firmware_class\/parameters\/path.*failed|avc: +denied.*(vendor_modprobe|firmware_load)/ { exit 1 }
    END { if (state!=4) exit 1 }
' | cmp - "$1"
echo 'PASS vendor_modprobe loaded 22 Senemos modules in order before the data checkpoint'
