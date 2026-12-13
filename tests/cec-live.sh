#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C

usage() {
    printf 'Usage: %s /dev/cecN status|topology|power-status|wake|active-source|standby|monitor\n' "$0" >&2
    exit 2
}

[[ $# == 2 && $1 =~ ^/dev/cec[0-9]+$ ]] || usage
case "$2" in
    status|topology|power-status|wake|active-source|standby|monitor) ;;
    *) usage ;;
esac
[[ -c $1 ]] || { printf 'CEC device is unavailable.\n' >&2; exit 3; }

ctl=(cec-ctl --device "$1")
adapter=$(timeout 5s "${ctl[@]}")
if [[ $2 == status ]]; then printf '%s\n' "$adapter"; fi
address=$(awk -F ' : ' '/Physical Address[[:space:]]*:/ {print $2; exit}' <<<"$adapter")
if [[ ! $address =~ ^[1-9a-f]([.][0-9a-f]){3}$ || $address == f.f.f.f ]]; then
    printf 'CEC physical address is unavailable. Check the HDMI sink and bridge.\n' >&2
    exit 4
fi
case "$2" in
    status) exit 0 ;;
    monitor) exec timeout 13s "${ctl[@]}" --monitor --monitor-time 10 ;;
esac

# The existing CEC session owns logical addresses and receives its own replies.
# Run as the session owner with a playback address already configured.
mask=$(awk -F ' : ' '/Logical Address Mask[[:space:]]*:/ {print $2; exit}' <<<"$adapter")
if [[ ! $mask =~ ^0x[0-9a-f]{4}$ ]] || (( (mask & 0x0910) == 0 )); then
    printf 'Configure a playback logical address in the existing CEC session.\n' >&2
    exit 5
fi
case "$2" in
    topology) exec timeout 15s "${ctl[@]}" --show-topology ;;
    power-status) exec timeout 6s "${ctl[@]}" --to 0 --give-device-power-status ;;
    wake) exec timeout 6s "${ctl[@]}" --to 0 --image-view-on ;;
    active-source) exec timeout 6s "${ctl[@]}" --to 15 --active-source "phys-addr=$address" ;;
    standby) exec timeout 6s "${ctl[@]}" --to 0 --standby ;;
esac
