#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline format and rejection tests only. No Android transport.
set -Eeuo pipefail
umask 077
testdir=$(cd -- "$(dirname -- "$0")" && pwd)
tool=$testdir/../../tools/boot/audit-android17-runtime.sh
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
"$tool" --observer > observer
sh -n observer
digest=$(printf '%064d' 1)
release=7.3.8-38-unstable
jq -n --arg release "$release" '{
    schema_version:1,architecture:"aarch64",device:"uke",android_api:37,
    evidence_class:"prelink",avb_root_flags:0,avb_system_flags:0,
    storage_admission:"uke-separate-fedora-v1",persist_block_readonly:true,
    metadata_encryption:"wrappedkey_v0",release_id:$release}' > receipt
cat > properties <<VALUES
ro.product.device uke
ro.build.version.sdk 37
ro.build.version.release 17
ro.boot.slot_suffix _b
ro.boot.vbmeta.digest $digest
ro.boot.vbmeta.device_state unlocked
ro.boot.flash.locked 0
ro.boot.verifiedbootstate orange
ro.boot.veritymode enforcing
ro.crypto.state encrypted
ro.crypto.type file
ro.crypto.metadata.enabled true
sys.boot_completed 1
init.svc.zygote running
init.svc.surfaceflinger running
init.svc.vold running
init.svc.servicemanager running
VALUES
observe() {
    uname() { if [[ $1 == -r ]]; then echo "$release"; else echo aarch64; fi; }
    cat() { [[ $1 == /proc/sys/kernel/osrelease ]]; echo "$release"; }
    getenforce() { echo Enforcing; }
    ps() { printf 'PID NAME\n1 init\n2 kthreadd\n'; }
    getprop() { awk -v key="$1" '$1==key {print $2}' properties; }
    pidof() { [[ $1 == system_server || $1 == com.android.systemui ]]; }
    timeout() {
        if [[ $* == '5 dumpsys SurfaceFlinger --display-id' ]]; then
            command cat mappings
            return "$display_status"
        fi
        if [[ $* == '5 service list' ]]; then
            command cat services
            return "$binder_status"
        fi
        [[ $1 == 5 && $2 == bootctl ]] || exit 2
        case "${*:3}" in
            get-number-slots) echo 2;;
            get-current-slot) echo "$current";;
            "get-suffix $current") echo "$suffix";;
            "is-slot-bootable $current") echo 1;;
            "is-slot-marked-successful $current") echo 1; return "$status";;
            *) exit 2;;
        esac
    }
    source "$1"
}
(observe observer) > live
audit=("$tool" receipt _b "$digest")
"${audit[@]}" live
refuse() { if "${audit[@]}" bad 2>error; then echo "Accepted invalid runtime: $1" >&2; exit 1; fi; }
for pair in 'verifiedbootstate green' 'flash.locked 1' 'device_state locked' 'release 7.3.8-uke-local' \
    'osrelease 7.3.8-39-unstable' 'slot_suffix _a' 'version.sdk 36' 'boot_completed 01' \
    'selinux Permissive' 'systemui stopped' 'surfaceflinger stopped' 'vbmeta.digest 1'; do
    awk -F '\t' -v key="${pair% *}" -v value="${pair#* }" 'BEGIN{OFS=FS} $1~(key "$"){$2=value} {print}' live > bad
    refuse "$pair"
done
sed '$d' live > bad
refuse missing
cat live live > bad
refuse duplicate
"$tool" --observer-with-slots > extended
sh -n extended
status=0
for current in 0 1; do
    if [[ $current == 0 ]]; then suffix=_a; else suffix=_b; fi
    sed -i "s/slot_suffix _[ab]/slot_suffix $suffix/" properties
    (observe extended) > confirmed
    audit=("$tool" --require-confirmed-slot receipt "$suffix" "$digest")
    "${audit[@]}" confirmed
    for key in slots current suffix bootable successful; do
        sed "/^hal\.$key\s/s/\t.*/\tinvalid/" confirmed > bad
        refuse "$key"
    done
    sed '/^hal\./d' confirmed > bad
    refuse absent
done
sed 's/^hal\.current\s.*/hal.current\t0/' confirmed > bad
refuse wrong_slot
sed 's/^hal\.successful\s.*/hal.successful\t0/' confirmed > bad
refuse unsuccessful
status=70
export -f observe
export current suffix status
if bash -c 'observe extended' > bad || [[ -s bad ]]; then exit 1; fi
status=0
"$tool" --observer-with-qtee > secure
sh -n secure
cat >> properties <<'VALUES'
init.svc.keystore2 running
init.svc.vendor.qseecomd running
init.svc.vendor.keymint-qti running
vendor.sys.listeners.registered true
VALUES
cat > names <<'NAMES'
Found 6 services:
0 android.hardware.security.keymint.IKeyMintDevice/default: [keymint]
1 android.security.maintenance: [maintenance]
2 android.system.keystore2.IKeystoreService/default: [keystore]
3 android.hardware.boot.IBootControl/default: [boot]
4 vold: [vold]
5 other.private.service: [other]
NAMES
export binder_status=0
cp names services
(observe secure) > ready
if grep -Fq 'private' ready; then exit 1; fi
audit=("$tool" --require-qtee receipt _b "$digest")
"${audit[@]}" ready
cp confirmed bad
refuse missing_qtee
sed '/^hal\./d' ready > bad
refuse missing_slots
for field in vendor.sys.listeners.registered init.svc.vendor.qseecomd init.svc.keystore2 \
        init.svc.vendor.keymint-qti binder.keymint binder.maintenance binder.keystore binder.boot binder.vold; do
    awk -F '\t' -v key="$field" 'BEGIN{OFS=FS} $1==key{$2="0"} {print}' ready > bad
    refuse "$field"
done
failed_observation() {
    if bash -c 'observe secure' > bad; then exit 1; fi
    refuse "$1"
}
sed '/android.security.maintenance/d' names > services
failed_observation missing_maintenance
sed 's|IKeyMintDevice/default|IKeyMintDevice/default2|' names > services
failed_observation wrong_keymint
cat names names > services
failed_observation duplicate
cp names services
binder_status=124
failed_observation timeout
binder_status=0
export display_status=0
"$tool" --observer-with-graphics > graphics
sh -n graphics
cat >> names <<'NAMES'
6 android.hardware.graphics.composer3.IComposer/default: [composer]
7 android.hardware.graphics.allocator.IAllocator/default: [allocator]
8 SurfaceFlinger: [surface]
9 SurfaceFlingerAIDL: [aidl]
10 display: [display]
11 input: [input]
12 window: [window]
NAMES
cat >> properties <<'VALUES'
init.svc.vendor.qti.hardware.display.allocator running
init.svc.vendor.qti.hardware.display.composer running
VALUES
cp names services
cat > pair <<'DISPLAYS'
Display 4611686018427387905 (HWC display 0): no display identification data
Display 4611686018427387906 (HWC display 18): port=1 pnpId=ABC displayName="private monitor"
Display virtual:0 (Virtual display): displayName="private origin"
DISPLAYS
cp pair mappings
(observe graphics) > dual
if grep -Eq '461168|private|HWC|pnpId' dual; then exit 1; fi
audit=("$tool" --require-graphics 2 receipt _b "$digest")
"${audit[@]}" dual
head -1 pair > mappings
(observe graphics) > bad
refuse single_display
"$tool" --require-graphics 1 receipt _b "$digest" bad
for field in graphics.physical binder.composer binder.allocator binder.flinger binder.flinger_aidl \
        binder.display binder.window binder.input binder.keymint init.svc.vendor.qti.hardware.display.allocator \
        init.svc.vendor.qti.hardware.display.composer; do
    awk -F '\t' -v key="$field" 'BEGIN{OFS=FS} $1==key{$2="0"} {print}' dual > bad
    refuse "$field"
done
graphics_failure() {
    if bash -c 'observe graphics' > bad; then echo "unexpected observation $1" >&2; exit 1; fi
    refuse "$1"
}
tail -1 pair > mappings
graphics_failure only_virtual
sed 's/7906 /7905 /' pair > mappings
graphics_failure duplicate_display
sed 's/display 18/display 0/' pair > mappings
graphics_failure duplicate_hwc
sed 's/display 18/display 018/' pair > mappings
graphics_failure padded_hwc
sed 's/18):/18x:/' pair > mappings
graphics_failure malformed
cp pair mappings
display_status=124
graphics_failure display_timeout
display_status=0
sed 's/SurfaceFlingerAIDL:/SurfaceFlingerAIDLExtra:/' names > services
graphics_failure missing_aidl
sed 's/IComposer\/default:/IComposer\/other:/' names > services
graphics_failure wrong_composer
cat names <(grep 'IAllocator' names) > services
graphics_failure duplicate_allocator
"$tool" --observer-with-msm > msm
sh -n msm
cp names services
sed -i '/^init.svc.vendor.qti.hardware.display\./d' properties
cat >> properties <<'VALUES'
init.svc.vendor.graphics.allocator running
init.svc.vendor.hwcomposer-3 running
ro.hardware.egl mesa
ro.hardware.vulkan freedreno
ro.hardware.gralloc minigbm
VALUES
(observe msm) > drm
cp drm bad
refuse msm_as_qti
audit=("$tool" --require-msm 2 receipt _b "$digest")
"${audit[@]}" drm
cp dual bad
refuse qti_as_msm
for field in init.svc.vendor.graphics.allocator init.svc.vendor.hwcomposer-3 \
        ro.hardware.gralloc ro.hardware.egl ro.hardware.vulkan graphics.physical \
        binder.composer binder.allocator binder.maintenance hal.successful; do
    awk -F '\t' -v key="$field" 'BEGIN{OFS=FS} $1==key{$2="wrong"} {print}' drm > bad
    refuse "$field"
done
echo 'init.svc.vendor.qti.hardware.display.composer running' >> properties
if bash -c 'observe msm' > bad; then echo 'accepted competing composers' >&2; exit 1; fi
refuse competing_composers
audit=("$tool" receipt _b "$digest")
cp live bad
jq '.evidence_class="inspection"' receipt > temp
mv temp receipt
refuse inspection
echo 'Runtime fixture and negative controls passed.'
