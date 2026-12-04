#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run with a fixture dispatcher built with -DUKE_BOOT_DISPATCH_VM_FIXTURE.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 6 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO FIXTURE_DISPATCHER FIXTURE_INIT KERNEL KERNEL_RELEASE NEW_OUTPUT_DIRECTORY" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
kernel=$(realpath -e -- "$4")
work=$(realpath -m -- "$6")
bash "$here/payload-contract.sh" "$1" "$2" "$3" "$5" "$work"
cd -- "$work"
image=$work/composed/unified-initramfs.cpio.gz
qemu=( "${QEMU_SYSTEM_X86_64:-qemu-system-x86_64}"
    -nodefaults -no-reboot -display none -monitor none -serial stdio
    -machine 'pc,accel=kvm:tcg' -m 256M -nic none
    -kernel "$kernel" -initrd "$image" )
cmdline='console=ttyS0 rdinit=/init senemos.boot=unified-v1 quiet panic=-1'

for target in linux android; do
    extra=
    if [[ $target == android ]]; then
        extra='uke.dispatch.fixture=android'
    fi
    timeout 40s "${qemu[@]}" -append "$cmdline $extra" \
        > "$target-boot.log" 2>&1
    grep -Fq "fixture-init: $target PASS" "$target-boot.log"
    sha256sum -c image.sha256
done

if [[ ${UKE_QEMU_VOLUME_KEY_TEST:-0} == 1 ]]; then
    guest=
    stop_guest() {
        if [[ -n $guest ]]; then
            kill "$guest" 2>/dev/null || :
            wait "$guest" 2>/dev/null || :
        fi
    }
    trap stop_guest EXIT
    for key in volumedown volumeup; do
        expected=linux
        if [[ $key == volumeup ]]; then expected=android; fi
        timeout 40s "${qemu[@]}" -qmp "unix:$key.qmp,server=on,wait=off" -append "$cmdline" \
            > "$key-boot.log" 2>&1 &
        guest=$!
        for ((attempt = 0; attempt < 500; attempt++)); do
            if grep -Fq 'press Volume Up now for Android' "$key-boot.log"; then break; fi
            kill -0 "$guest"
            sleep 0.02
        done
        grep -Fq 'press Volume Up now for Android' "$key-boot.log"
        {
            printf '%s\n' '{"execute":"qmp_capabilities"}'
            jq -nc --arg key "$key" '{execute:"send-key",id:"volume-key",arguments:{keys:[{type:"qcode",data:$key}]}}'
        } | socat -t 1 - "UNIX-CONNECT:$key.qmp" > "$key-qmp.log"
        wait "$guest"
        guest=
        jq -es '[.[] | select(.id=="volume-key") | has("return")] == [true]' "$key-qmp.log" > /dev/null
        grep -Fq "fixture-init: $expected PASS" "$key-boot.log"
        sha256sum -c image.sha256
    done
    trap - EXIT
fi
