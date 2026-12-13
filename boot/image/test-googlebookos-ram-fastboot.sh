#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077

fail() { printf 'GooglebookOS RAM test: %s\n' "$*" >&2; exit 1; }

[[ $# == 4 && $1 =~ ^[1-9][0-9]*-[1-9][0-9]*(\.[1-9][0-9]*)*$ && $3 =~ ^[a-f0-9]{64}$ ]] ||
    fail "usage: ${0##*/} FASTBOOT_USB_PORT PROBE_IMG EXPECTED_SHA256 NEW_OUTPUT_DIR"
port=$1
[[ -f $2 && ! -L $2 && ! -e $4 && ! -L $4 ]] || fail 'expected a regular image and a new output directory'
usb=/sys/bus/usb/devices/$port
observer=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/observe-googlebookos-ram-probe.sh
for tool in fastboot sha256sum jq timeout; do command -v "$tool" >/dev/null || fail "missing host tool $tool"; done

fastboot_on_port() {
    [[ -r $usb/idVendor && -r $usb/idProduct && -r $usb/serial &&
       $(<"$usb/idVendor") == 18d1 && $(<"$usb/idProduct") == d00d && $(<"$usb/serial") == "$serial" ]]
}
getvar() {
    local key=$1 response line value= count=0
    response=$(timeout --kill-after=2s 10s fastboot -s "$serial" getvar "$key" 2>&1) || return 1
    while IFS= read -r line; do
        line=${line//$'\r'/}
        line=${line#'(bootloader) '}
        case $line in
            "$key: "*) read -r value <<< "${line#"$key: "}"; count=$((count + 1)) ;;
        esac
    done <<< "$response"
    [[ $count == 1 && -n $value ]] || return 1
    printf '%s\n' "$value"
}

[[ -r $usb/serial ]] || fail 'connect the Uke in bootloader Fastboot on the selected port'
serial=$(<"$usb/serial")
[[ $serial =~ ^[[:alnum:]_.-]+$ ]] && fastboot_on_port || fail 'the selected port does not identify a Fastboot endpoint'
for requirement in product=uke is-userspace=no unlocked=yes snapshot-update-status=none; do
    key=${requirement%=*}
    [[ $(getvar "$key") == "${requirement#*=}" ]] || fail "unexpected $key"
done
slot=$(getvar current-slot) || fail 'cannot read the current slot'
[[ $slot == a || $slot == b ]] || fail 'unrecognized active slot'
[[ $(getvar "slot-successful:$slot") == yes && $(getvar "slot-unbootable:$slot") == no ]] ||
    fail 'the current slot must be bootable and successful'

exec 3< "$2"
image=/proc/self/fd/3
[[ -f $image ]] || fail 'could not open the probe image'
digest=$(sha256sum "$image")
[[ ${digest%% *} == "$3" ]] || fail 'probe image hash differs'
mkdir -- "$4"
output=$(realpath -e -- "$4")
bash "$observer" "$port" "$output/observation" > "$output/observer.log" 2>&1 &
watch=$!
cleanup() {
    kill "$watch" 2>/dev/null || :
    wait "$watch" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
states=$output/observation/usb-states.log
for _ in {1..30}; do
    [[ -s $states ]] && break
    kill -0 "$watch" 2>/dev/null || fail 'the USB observer exited before the boot request'
    sleep .1
done
[[ -s $states ]] && fastboot_on_port || fail 'the initial Fastboot observation is missing'
[[ $(getvar current-slot) == "$slot" && $(getvar snapshot-update-status) == none ]] ||
    fail 'the slot or snapshot state changed before the test'
fastboot_on_port || fail 'Fastboot disconnected before the test'

boot_status=0
timeout --kill-after=2s 45s fastboot -s "$serial" boot "$image" > "$output/fastboot.log" 2>&1 || boot_status=$?
wait "$watch" || fail 'the USB observer did not finish normally'
trap - EXIT INT TERM
bash "${observer%/*}/summarize-googlebookos-ram-fastboot.sh" "$slot" "$boot_status" "$3" "$output/observation" \
    | tee "$output/result.json"
