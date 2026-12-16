#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare selected live values with independent prelink and slot evidence.
# This tool does not select a device, run ADB, or mark a slot successful.
set -Eeuo pipefail
export LC_ALL=C
if [[ $# == 1 && ( $1 == --observer || $1 == --observer-with-slots ||
        $1 == --observer-with-qtee || $1 == --observer-with-graphics || $1 == --observer-with-msm ) ]]; then
    if [[ $1 != --observer ]]; then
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
    if [[ $1 == --observer-with-qtee || $1 == --observer-with-graphics || $1 == --observer-with-msm ]]; then
        cat <<'QTEE'
for key in init.svc.keystore2 init.svc.vendor.qseecomd init.svc.vendor.keymint-qti \
        vendor.sys.listeners.registered; do
    value=$(getprop "$key")
    printf '%s\t%s\n' "$key" "$value"
done
services=$(timeout 5 service list)
registration() {
    entry=$1
    found=0
    while read -r number name rest; do
        case "$number" in ''|*[!0-9]*) continue;; esac
        if [ "$name" = "${entry#*=}:" ]; then
            [ "$found" = 0 ] || exit 1
            found=1
        fi
    done <<LIST
$services
LIST
    [ "$found" = 1 ] || exit 1
    printf 'binder.%s\t1\n' "${entry%%=*}"
}
registration keymint=android.hardware.security.keymint.IKeyMintDevice/default
registration maintenance=android.security.maintenance
registration keystore=android.system.keystore2.IKeystoreService/default
registration boot=android.hardware.boot.IBootControl/default
registration vold=vold
QTEE
        if [[ $1 == --observer-with-graphics || $1 == --observer-with-msm ]]; then
            if [[ $1 == --observer-with-msm ]]; then
                cat <<'MSM'
for key in init.svc.vendor.qti.hardware.display.allocator init.svc.vendor.qti.hardware.display.composer; do
    value=$(getprop "$key")
    [ -z "$value" ] || exit 1
done
graphics_keys='init.svc.vendor.graphics.allocator init.svc.vendor.hwcomposer-3 ro.hardware.gralloc ro.hardware.egl ro.hardware.vulkan'
MSM
            else
                echo "graphics_keys='init.svc.vendor.qti.hardware.display.allocator init.svc.vendor.qti.hardware.display.composer'"
            fi
            cat <<'GRAPHICS'
registration composer=android.hardware.graphics.composer3.IComposer/default
registration allocator=android.hardware.graphics.allocator.IAllocator/default
registration flinger=SurfaceFlinger
registration flinger_aidl=SurfaceFlingerAIDL
registration display=display
registration window=window
registration input=input
for key in $graphics_keys; do
    value=$(getprop "$key")
    printf '%s\t%s\n' "$key" "$value"
done
# Keep connector IDs, EDID names and virtual display names on the device.
displays=$(timeout 5 dumpsys SurfaceFlinger --display-id)
physical=0
seen_display=' '
seen_hwc=' '
while read -r kind identifier type label token description; do
    [ "$kind" = Display ] || exit 1
    if [ "$type" = '(Virtual' ] && [ "$label" = 'display):' ]; then continue; fi
    [ "$type" = '(HWC' ] && [ "$label" = display ] && [ -n "$description" ] || exit 1
    hwc=${token%\):}
    [ "$hwc" != "$token" ] || exit 1
    for id in "$identifier" "$hwc"; do
        case "$id" in ''|*[!0-9]*|0?*) exit 1;; esac
        [ "${#id}" -le 20 ] || exit 1
    done
    case "$seen_display" in *" $identifier "*) exit 1;; esac
    case "$seen_hwc" in *" $hwc "*) exit 1;; esac
    seen_display="$seen_display$identifier "
    seen_hwc="$seen_hwc$hwc "
    physical=$((physical + 1))
    [ "$physical" -le 16 ] || exit 1
done <<LIST
$displays
LIST
[ "$physical" -gt 0 ] || exit 1
printf 'graphics.physical\t%s\n' "$physical"
unset displays seen_display seen_hwc identifier description token hwc id
GRAPHICS
        fi
        echo 'unset services'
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
qtee=0
graphics=0
msm=0
if [[ ${1:-} == --require-graphics || ${1:-} == --require-msm ]]; then
    if [[ $1 == --require-msm ]]; then msm=1; fi
    [[ ${2:-} =~ ^([1-9]|1[0-6])$ ]] || exit 2
    graphics=$2
    slots=1
    qtee=1
    shift 2
elif [[ ${1:-} == --require-confirmed-slot || ${1:-} == --require-qtee ]]; then
    slots=1
    if [[ $1 == --require-qtee ]]; then qtee=1; fi
    shift
fi
[[ $# == 4 ]] || {
    echo "Usage: $0 --observer[-with-{slots,qtee,graphics,msm}] | [--require-confirmed-slot|--require-qtee|--require-{graphics,msm} COUNT] ANDROID_RAMDISK_JSON _a|_b VBMETA_DIGEST OBSERVATION" >&2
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
awk -F '\t' -v release="$release" -v slot="$2" -v digest="$3" -v slots="$slots" -v qtee="$qtee" -v graphics="$graphics" -v msm="$msm" '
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
        if (qtee) {
            want["init.svc.keystore2"]=want["init.svc.vendor.qseecomd"]="running"
            want["init.svc.vendor.keymint-qti"]="running"
            want["vendor.sys.listeners.registered"]="true"
            want["binder.keymint"]=want["binder.maintenance"]=want["binder.keystore"]="1"
            want["binder.boot"]=want["binder.vold"]="1"
        }
        if (graphics) {
            if (msm) {
                want["init.svc.vendor.graphics.allocator"]="running"
                want["init.svc.vendor.hwcomposer-3"]="running"
                want["ro.hardware.gralloc"]="minigbm"
                want["ro.hardware.egl"]="mesa"
                want["ro.hardware.vulkan"]="freedreno"
            } else {
                want["init.svc.vendor.qti.hardware.display.allocator"]="running"
                want["init.svc.vendor.qti.hardware.display.composer"]="running"
            }
            want["binder.composer"]=want["binder.allocator"]="1"
            want["binder.flinger"]=want["binder.flinger_aidl"]="1"
            want["binder.display"]=want["binder.window"]=want["binder.input"]="1"
            want["graphics.physical"]=graphics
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
if (( qtee )); then
    echo 'Listener readiness and Binder registrations observed. Hardware key operations remain untested.'
fi
if (( graphics )); then
    echo "Graphics registrations and $graphics physical display mappings observed. Visible frames and input remain untested."
fi
