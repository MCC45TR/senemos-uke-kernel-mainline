#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

[[ $# == 2 && $1 =~ ^[1-9][0-9]*-[1-9][0-9]*(\.[1-9][0-9]*)*$ ]] || {
    printf 'Usage: %s FASTBOOT_USB_PORT NEW_OUTPUT_DIR\n' "${0##*/}" >&2
    exit 64
}
usb=/sys/bus/usb/devices/$1
[[ -r $usb/idVendor && $(<"$usb/idVendor") == 18d1 &&
   -r $usb/idProduct && $(<"$usb/idProduct") == d00d ]] || {
    printf 'Expected a bootloader Fastboot endpoint on the selected USB port.\n' >&2
    exit 1
}
mkdir -- "$2"
output=$(realpath -e -- "$2")
reader=
cleanup() {
    if [[ -n $reader ]]; then
        kill "$reader" 2>/dev/null || :
        wait "$reader" 2>/dev/null || :
        reader=
    fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

observe_acm() {
    local tty=$1
    if [[ ! -r $tty || ! -w $tty ]]; then
        printf 'USB probe observed. Host account lacks serial access to %s.\n' "$tty" > "$output/acm-status.txt"
    elif timeout 2s stty -F "$tty" raw -echo -hupcl < /dev/null; then
        exec timeout 38s head -c 65536 "$tty" > "$output/acm-raw.bin"
    fi
}

previous=
deadline=$((SECONDS + 145))
while (( SECONDS < deadline )); do
    vendor=$(cat "$usb/idVendor" 2>/dev/null || :)
    product=$(cat "$usb/idProduct" 2>/dev/null || :)
    label=$(cat "$usb/product" 2>/dev/null || :)
    state="$vendor:$product $label"
    if [[ $state != "$previous" ]]; then
        printf '%s %s\n' "$(date --iso-8601=seconds)" "$state" | tee -a "$output/usb-states.log"
        previous=$state
    fi
    if [[ $state == '1d6b:0104 Uke GBOS RAM probe' && ! -e $output/probe-configuration.txt ]]; then
        configuration=$(head -c 128 "$usb/configuration" 2>/dev/null || :)
        if [[ $configuration == 'GBOS-PID1 '* ]]; then
            printf '%s\n' "$configuration" > "$output/probe-configuration.txt"
        fi
    fi
    if [[ $state == '1d6b:0104 Uke GBOS RAM probe' && -z $reader ]]; then
        # The reader stays independent of the USB state loop and the Fastboot process.
        for path in "$usb":*/tty/ttyACM*; do
            [[ -e $path && -c /dev/${path##*/} ]] || continue
            observe_acm "/dev/${path##*/}" > "$output/acm-observer.log" 2>&1 &
            reader=$!
            break
        done
    fi
    [[ $state != '1d6b:0104 Uke USB debug' ]] || break
    sleep 0.25
done

cleanup
if [[ -f $output/acm-raw.bin ]]; then
    tr -d '\r' < "$output/acm-raw.bin" | grep -a '^UKE_GBOS_RAM ' > "$output/acm-markers.txt" || :
fi
