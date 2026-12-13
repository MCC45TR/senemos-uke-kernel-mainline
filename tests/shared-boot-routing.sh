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
