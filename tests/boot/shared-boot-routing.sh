#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
. "$1"

run_case() (
    expected=$1
    flags=$2
    selection=$3
    expected_status=$4
    actual=''
    work=$(mktemp)
    trap 'unlink "$work"' EXIT
    record() { printf '%s ' "$1" >> "$work"; }
    has() { case "$flags" in *"$1"*) :;; *) return 1;; esac; }
    shared_boot_normal() { record normal; has n; }
    shared_boot_load_profile() { record profile; has p; }
    shared_boot_settle() { record settle; has s; }
    shared_boot_read_registration() { record registration; has g; }
    shared_boot_probe_fedora() { record fedora; has f; }
    shared_boot_probe_android() { record android; has a; }
    shared_boot_probe_rescue() { record rescue; has r; }
    shared_boot_confirm_layout() { record counted; has c; }
    shared_boot_select() {
        record "select:$1$2$3"
        printf '%s\n' "$selection"
    }
    shared_boot_publish() { record published; }
    shared_boot_prepare_android() { record android-prepare; has h; }
    shared_boot_switch_android() { record android-switch; }
    shared_boot_prepare_rescue() { record rescue-prepare; has h; }
    shared_boot_switch_rescue() { record rescue-switch; }

    status=0
    shared_boot_coordinate || status=$?
    actual=$(cat "$work")
    [ "$status" = "$expected_status" ] && [ "$actual" = "$expected " ] || {
        echo "Route $selection [$flags] returned $status with '$actual'" >&2
        exit 1
    }
)

run_case 'normal' '' none 0
run_case 'normal profile' n none 1
run_case 'normal profile settle' np none 1
run_case 'normal profile settle registration' nps none 0
run_case 'normal profile settle registration fedora android rescue select:100' npsgf fedora 0
run_case 'normal profile settle registration fedora android rescue counted select:100' npsgfa fedora 0
run_case 'normal profile settle registration fedora android rescue counted select:110 published' npsgfac fedora 0
run_case 'normal profile settle registration fedora android rescue counted select:110 android-prepare' npsgfac android 1
run_case 'normal profile settle registration fedora android rescue counted select:110 android-prepare android-switch' npsgfach android 1
run_case 'normal profile settle registration fedora android rescue select:100' npsgf android 1
run_case 'normal profile settle registration fedora android rescue select:001 rescue-prepare rescue-switch' npsgrh rescue 1
echo 'Initramfs routing preserves non-normal boot and blocks fall-through after Android or rescue preparation.'

# The command line must be parsed literally. Subsequent partition discovery
# in the same shell must still be able to enumerate block devices.
(
    work=$(mktemp -d)
    trap 'find "$work" -depth -delete' EXIT
    sed -n '/^root_is_fedora()/,/^[})]$/p' "${1%/*}/shared-boot-initrd.sh" >"$work/root"
    . "$work/root"
    cd "$work"
    mkdir -p block/a block/b
    touch block/a/uevent block/b/uevent root=PARTLABEL=linux
    cat() { [ "$1" = /proc/cmdline ] && printf '%s\n' "$args"; }
    set +f
    for args in 'root=PARTLABEL=linux' 'root=PARTLABEL=linux root=other' 'root=*' 'root=PARTLABEL=userdata'; do
        if root_is_fedora; then
            [ "$args" = 'root=PARTLABEL=linux' ]
        else
            [ "$args" != 'root=PARTLABEL=linux' ]
        fi
        set -- block/*/uevent
        [ "$#" = 2 ] && [ "$1" = block/a/uevent ] && [ "$2" = block/b/uevent ] || {
            echo 'Root validation disabled partition enumeration' >&2
            exit 1
        }
    done
    set -f
    args='root=PARTLABEL=linux'
    root_is_fedora
    case $- in *f*) ;; *) exit 1;; esac
)

# Exercise the real probe and prepare functions with no device access.
(
    work=$(mktemp -d)
    trap 'rm -f "$work/functions" "$work/calls";rmdir "$work"' EXIT
    sed -n '/^shared_boot_probe_android() {$/,/^}$/p
            /^shared_boot_prepare_android() {$/,/^}$/p' "${1%/*}/shared-boot-initrd.sh" >"$work/functions"
    . "$work/functions"
    fedora_id=f android_id=a super_id=s android=adapter release=fixture
    trusted_file() { return 0; }
    resolve_partition() {
        case "$1:$2" in f:linux|a:userdata|s:super) ;; *) return 1;; esac
        case "$1" in
            "$absent") return 1;;
            "$changed") echo /dev/other;;
            *) echo "/dev/$2";;
        esac
    }
    # A failed adapter invocation must not reach the mountinfo check.
    adapter() {
        echo "$*" >>"$work/calls"
        [ "$1" = probe ]
    }
    changed=''
    for absent in f a s;do
        if shared_boot_probe_android;then exit 1;fi
    done
    [ ! -e "$work/calls" ]
    absent=''
    shared_boot_probe_android
    for changed in f a s;do
        if shared_boot_prepare_android;then exit 1;fi
    done
    changed=''
    for absent in f a s;do
        if shared_boot_prepare_android;then exit 1;fi
    done
    absent=''
    if shared_boot_prepare_android;then exit 1;fi
    [ "$(cat "$work/calls")" = "probe /dev/userdata /dev/super fixture
prepare /dev/userdata /dev/super fixture /sysroot.android" ]
)
echo 'Android handoff rejects missing or changed registered partitions after menu selection.'

# No device accesses. Intercept the fixed loader and the udev barrier.
(
    work=$(mktemp -d)
    trap 'find "$work" -depth -delete' EXIT
    sed -n '/^shared_boot_menu_display() {$/,/^}$/ {
        s@/etc/initrd-release@./initrd-release@g
        p
    }' "${1%/*}/shared-boot-initrd.sh" >"$work/menu"
    cd "$work"
    . ./menu
    shared_boot_normal() { [ "$fail" != normal ]; }
    shared_boot_load_profile() { [ "$fail" != profile ]; }
    cat() { [ "$1" = /proc/cmdline ] && printf '%s\n' "$args"; }
    timeout() {
        [ "$#" = 6 ] && [ "$1 $2 $4 $5" = "-k 1s modprobe --ignore-install" ] || exit 1
        calls="$calls $3/$6"
        [ "$fail" != "$6" ]
    }
    udevadm() { [ "$*" = "settle --timeout=2" ] || exit 1; calls="$calls settled"; }
    run_menu() {
        calls='' fail=$1
        if shared_boot_menu_display;then [ "$fail" = success ];else [ "$fail" != success ];fi
        [ "$calls" = "$2" ] || exit 1
    }
    args='root=PARTLABEL=linux'
    run_menu missing ''
    touch initrd-release
    run_menu normal ''
    run_menu profile ''
    args='root=PARTLABEL=linux senemos.debug=cdc-acm'
    run_menu debug ''
    args='root=PARTLABEL=linux'
    run_menu msm ' 8s/msm'
    run_menu panel_xiaomi_o82 ' 8s/msm 4s/panel_xiaomi_o82'
    run_menu nt36532_uke_touch ' 8s/msm 4s/panel_xiaomi_o82 4s/nt36532_uke_touch'
    run_menu success ' 8s/msm 4s/panel_xiaomi_o82 4s/nt36532_uke_touch settled'
    echo 'PASS menu driver sequence, partial failure, profile, normal boot and serial debug exclusions'
)
