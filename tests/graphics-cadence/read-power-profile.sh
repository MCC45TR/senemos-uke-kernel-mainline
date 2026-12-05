#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only

read_power_profile() {
    local value

    value=$(busctl --system get-property org.freedesktop.UPower.PowerProfiles \
        /org/freedesktop/UPower/PowerProfiles org.freedesktop.UPower.PowerProfiles ActiveProfile) || return
    if ! [[ $value =~ ^s\ \"(power-saver|balanced|performance)\"$ ]]; then
        printf 'PowerProfiles returned an unknown active profile\n' >&2
        return 65
    fi
    printf '%s\n' "${BASH_REMATCH[1]}"
}
