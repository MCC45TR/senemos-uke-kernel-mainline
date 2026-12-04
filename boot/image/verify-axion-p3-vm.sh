#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the runtime evidence from the source-built common boot replay.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 2 && -d $1 && ! -L $1 && $2 =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+-unstable$ ]] || {
    printf 'Usage: %s REPLAY_DIRECTORY KERNEL_RELEASE\n' "${0##*/}" >&2
    exit 64
}

release=$2
cd -- "$1"

require_marker() {
    local serial=$1 marker=$2
    if ! grep -aFq -- "$marker" "$serial"; then
        printf '%s is missing required boot evidence: %s\n' "$serial" "$marker" >&2
        return 1
    fi
}

for serial in fedora.serial axion.serial; do
    [[ -f $serial && -s $serial && ! -L $serial ]]
    require_marker "$serial" "Linux version $release "
    require_marker "$serial" 'Load bootconfig:'
    require_marker "$serial" 'uke_helper_handoff=exact_axion_normal_helpers'
done

require_marker fedora.serial 'handing PID 1 to Linux (linux)'
require_marker fedora.serial 'fedora login:'
require_marker axion.serial 'handing PID 1 to Android (axionos-2.9-20261123-uke)'
require_marker axion.serial 'init second stage started!'
require_marker axion.serial 'servicemanager: Starting sm instance on /dev/binder'
require_marker axion.serial "started service 'vold' has pid "
require_marker axion.serial 'serviceName: vold'
require_marker axion.serial 'start_waiting_for_property("vendor.senemos.boot_modules.ready", "1"): already set'
require_marker axion.serial 'Returning avb_handle with status: Success'
if [[ $(grep -aFc 'Built verity table' axion.serial) != 7 ]]; then
    printf '%s\n' 'AxionOS did not report the seven expected verity tables.' >&2
    exit 1
fi

if grep -aEq "((ro|vendor)\.boot\.verifiedbootstate|oplusboot\.verifiedbootstate)' set successfully to 'green'|((ro|vendor)\.boot\.vbmeta\.device_state)' set successfully to 'locked'|ro\.boot\.flash\.locked' set successfully to '1'" axion.serial; then
    printf '%s\n' 'AxionOS published an incorrect trust state for the unlocked VM.' >&2
    exit 1
fi
if grep -aFq 'senemos-vm-trust ' axion.serial; then
    printf '%s\n' 'A diagnostic trust witness is present in the source-built replay.' >&2
    exit 1
fi

printf '%s\n' 'Fedora login and AxionOS init, Binder, vold and dm-verity tables observed in QEMU.'
