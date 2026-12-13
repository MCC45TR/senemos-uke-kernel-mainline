#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the installed Uke IMEM timing ABI against the original DT clock.
set -euo pipefail

if (( $# == 0 )); then
    printf 'Usage: %s ssh [options] user@uke\n' "$0" >&2
    exit 2
fi

"$@" 'bash -s' <<'REMOTE'
set -euo pipefail
export LC_ALL=C

fail() { printf '%s\n' "$1" >&2; exit 1; }

dt=/sys/firmware/devicetree/base
imem=/sys/bus/platform/devices/14680000.qcom,msm-imem
timer=$dt/soc/qcom,mpm2-sleep-counter@c221000/clock-frequency
tr '\0' '\n' < "$dt/compatible" | grep -Fx xiaomi,uke >/dev/null || fail 'Expected xiaomi,uke.'
tr '\0' '\n' < "$dt/compatible" | grep -Fx qcom,sm7675 >/dev/null || fail 'Expected qcom,sm7675.'
[[ -r $imem/boot_stats/clock_frequency_hz ]] || fail 'IMEM boot timing sysfs provider is unavailable.'
[[ $(basename "$(realpath "$imem/driver")") == qcom-imem-boot-stats ]] || fail 'Unexpected IMEM driver.'

read_counter() {
    local field=$1 value
    if ! value=$(cat "$imem/boot_stats/$field"); then
        fail "Cannot read $field."
    fi
    [[ $value =~ ^(0|[1-9][0-9]{0,15})$ ]] || fail "Invalid $field."
    printf '%s\n' "$value"
}

boot=$(< /proc/sys/kernel/random/boot_id)
read -r -a bytes <<< "$(od -An -v -tu1 "$timer")"
(( ${#bytes[@]} == 4 )) || fail 'Invalid DT clock frequency cell.'
dt_hz=$((bytes[0] * 16777216 + bytes[1] * 65536 + bytes[2] * 256 + bytes[3]))
clock_hz=$(read_counter clock_frequency_hz)
(( clock_hz > 0 && clock_hz == dt_hz )) || fail 'Reported frequency differs from the DT clock.'

boot_start=$(read_counter bootloader_start_ticks)
boot_end=$(read_counter bootloader_end_ticks)
boot_duration=$(read_counter bootloader_duration_us)
(( boot_start < boot_end && boot_end < 4294967295 )) || fail 'Invalid bootloader interval.'
(( boot_duration == (boot_end - boot_start) * 1000000 / clock_hz )) || fail 'Wrong bootloader duration.'

load_start=$(read_counter kernel_load_start_ticks)
load_end=$(read_counter kernel_load_end_ticks)
load_duration=$(read_counter kernel_load_duration_us)
(( load_start != 0 && boot_start <= load_start && load_start < load_end && load_end <= boot_end )) ||
    fail 'Invalid kernel-load interval.'
(( load_duration == (load_end - load_start) * 1000000 / clock_hz )) || fail 'Wrong kernel-load duration.'
[[ $boot == "$(< /proc/sys/kernel/random/boot_id)" ]] || fail 'Boot changed during the probe.'

printf '# Linux %s, MPM counter %s Hz\n' "$(uname -r)" "$clock_hz"
printf 'phase\tstart_ticks\tend_ticks\tduration_us\n'
printf 'bootloader\t%s\t%s\t%s\n' "$boot_start" "$boot_end" "$boot_duration"
printf 'kernel_load\t%s\t%s\t%s\n' "$load_start" "$load_end" "$load_duration"
REMOTE
