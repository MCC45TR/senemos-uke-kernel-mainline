#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare selected live values with independent prelink and slot evidence.
# This tool does not select a device, run ADB, or mark a slot successful.
set -Eeuo pipefail
export LC_ALL=C
if [[ $# == 1 && ( $1 == --observer || $1 == --observer-with-slots ) ]]; then
    if [[ $1 == --observer-with-slots ]]; then
        cat <<'SLOTS'
set -eu
count=$(timeout 5 bootctl get-number-slots)
slot=$(timeout 5 bootctl get-current-slot)
case "$slot" in 0|1) ;; *) exit 1;; esac
suffix=$(timeout 5 bootctl get-suffix "$slot")
bootable=$(timeout 5 bootctl is-slot-bootable "$slot")
successful=$(timeout 5 bootctl is-slot-marked-successful "$slot")
printf 'hal.slots\t%s\nhal.current\t%s\nhal.suffix\t%s\nhal.bootable\t%s\nhal.successful\t%s\n' \
    "$count" "$slot" "$suffix" "$bootable" "$successful"
SLOTS
    fi
    cat <<'ANDROID'
set -eu
printf 'architecture\t%s\nrelease\t%s\nosrelease\t%s\nselinux\t%s\n' \
    "$(uname -m)" "$(uname -r)" "$(cat /proc/sys/kernel/osrelease)" "$(getenforce)"
ps -A -o PID,NAME | while read -r pid name; do
    if [ "$pid" = 1 ]; then printf 'pid1\t%s\n' "$name"; fi
done
for key in ro.product.device ro.build.version.sdk ro.build.version.release \
    ro.boot.slot_suffix ro.boot.vbmeta.digest ro.boot.vbmeta.device_state \
    ro.boot.flash.locked ro.boot.verifiedbootstate ro.boot.veritymode \
    ro.crypto.state ro.crypto.type ro.crypto.metadata.enabled sys.boot_completed \
    init.svc.zygote init.svc.surfaceflinger init.svc.vold init.svc.servicemanager; do
    printf '%s\t%s\n' "$key" "$(getprop "$key")"
done
for name in system_server com.android.systemui; do
    pidof "$name" >/dev/null || exit 1
    printf '%s\trunning\n' "$name"
done
ANDROID
    exit 0
fi
slots=0
if [[ ${1:-} == --require-confirmed-slot ]]; then
    slots=1
    shift
fi
[[ $# == 4 ]] || {
    echo "Usage: $0 --observer | --observer-with-slots | [--require-confirmed-slot] ANDROID_RAMDISK_JSON _a|_b VBMETA_DIGEST OBSERVATION" >&2
    exit 2
}
[[ -f $1 && ! -L $1 && -f $4 && ! -L $4 && $(stat -c%s "$4") -le 4096 ]]
[[ $2 == _a || $2 == _b ]]
[[ $3 =~ ^[0-9a-f]{64}$ && ! $3 =~ ^0+$ ]]
release=$(jq -ser '
    select(length==1) | .[0] |
    select(.schema_version==1 and .architecture=="aarch64" and .device=="uke" and
           .android_api==37 and .evidence_class=="prelink" and
           .avb_root_flags==0 and .avb_system_flags==0 and
           .storage_admission=="uke-separate-fedora-v1" and
           .persist_block_readonly==true and .metadata_encryption=="wrappedkey_v0") |
    .release_id | select(test("^7[.]3[.][0-9]+-[1-9][0-9]*-unstable$"))' "$1")
awk -F '\t' -v release="$release" -v slot="$2" -v digest="$3" -v slots="$slots" '
    BEGIN {
        want["architecture"]="aarch64"
        want["release"]=want["osrelease"]=release
        want["selinux"]="Enforcing"
        want["pid1"]="init"
        want["ro.product.device"]="uke"
        want["ro.build.version.sdk"]="37"
        want["ro.build.version.release"]="17"
        want["ro.boot.slot_suffix"]=slot
        if (slots) {
            want["hal.slots"]="2"
            want["hal.current"]=(slot=="_a" ? "0" : "1")
            want["hal.suffix"]=slot
            want["hal.bootable"]=want["hal.successful"]="1"
        }
        want["ro.boot.vbmeta.digest"]=digest
        want["ro.boot.vbmeta.device_state"]="unlocked"
        want["ro.boot.flash.locked"]="0"
        want["ro.boot.verifiedbootstate"]="orange"
        want["ro.boot.veritymode"]="enforcing"
        want["ro.crypto.state"]="encrypted"
        want["ro.crypto.type"]="file"
        want["ro.crypto.metadata.enabled"]="true"
        want["sys.boot_completed"]="1"
        want["init.svc.zygote"]=want["init.svc.surfaceflinger"]="running"
        want["init.svc.vold"]=want["init.svc.servicemanager"]="running"
        want["system_server"]=want["com.android.systemui"]="running"
    }
    NF!=2 || !($1 in want) || seen[$1]++ {bad=1; next}
    ("x" $2)!=("x" want[$1]) {print "Runtime mismatch: " $1 > "/dev/stderr"; bad=1}
    END {
        for (key in want) if (!seen[key]) {print "Missing observation: " key > "/dev/stderr"; bad=1}
        exit bad
    }' "$4"
printf 'Android 17 runtime fields match Uke %s, suffix %s. Display and hardware still need separate qualification.\n' "$release" "$2"
if (( slots )); then
    echo 'Boot Control reports the running slot as bootable and already successful.'
else
    echo 'Boot Control slot status was not checked.'
fi
