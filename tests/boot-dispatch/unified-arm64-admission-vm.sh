#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the production ARM64 selector with the same kernel in both boots.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 3 ]] || {
    echo "Usage: ${0##*/} BOOT_IMAGE_TOOL VERIFIED_BOOT_IMAGE NEW_OUTPUT_DIRECTORY" >&2
    exit 2
}
boot_image_tool=$(realpath -e -- "$1")
boot_image=$(realpath -e -- "$2")
qemu=${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}
dtc=${DTC:-dtc}
mkdir -- "$3"
cd -- "$3"

sha256sum -- "$boot_image" > boot.sha256
"$boot_image_tool" extract "$boot_image" Image
sha256sum Image > kernel.sha256

machine=(-machine virt -cpu max -smp 2 -m 2G -nodefaults -nic none)
"$qemu" "${machine[@]}" -machine dumpdtb=virt.dtb -display none -monitor none
"$dtc" -I dtb -O dts -o virt.dts virt.dtb 2> dtc.log
# QEMU's powerdown command pulses the PL061 pin wired to this gpio-keys node.
sed '/poweroff {/,/};/s/linux,code = <0x74>/linux,code = <0x73>/' virt.dts > volume-up.dts
grep -Fq 'linux,code = <0x73>;' volume-up.dts
"$dtc" -I dts -O dtb -o volume-up.dtb volume-up.dts 2>> dtc.log

# The name is valid but its virtual controller is deliberately foreign.
truncate -s 8M foreign.raw
printf 'label: gpt\nsize=4M, name="metadata"\n' | sfdisk foreign.raw > sfdisk.log

guest=("$qemu" "${machine[@]}" -dtb volume-up.dtb -kernel Image
    -append 'console=ttyAMA0' -no-reboot -display none -monitor none -serial stdio
    -drive if=none,id=testdisk,format=raw,readonly=on,file=foreign.raw
    -device virtio-blk-device,drive=testdisk)

guest_pid=
stop_guest() {
    if [[ -n $guest_pid ]]; then
        kill "$guest_pid" 2>/dev/null || :
        wait "$guest_pid" 2>/dev/null || :
        guest_pid=
    fi
}
trap stop_guest EXIT

timeout 30s "${guest[@]}" > fedora.log 2>&1 &
guest_pid=$!
for ((attempt = 0; attempt < 250; attempt++)); do
    if grep -Eq 'comm=systemd;|systemd\[1\]' fedora.log; then break; fi
    kill -0 "$guest_pid"
    sleep 0.1
done
grep -Fq 'handing PID 1 to Linux (linux)' fedora.log
grep -Eq 'comm=systemd;|systemd\[1\]' fedora.log
stop_guest
sha256sum -c boot.sha256 kernel.sha256

timeout 30s "${guest[@]}" -qmp unix:volume.qmp,server=on,wait=off -S > android-refusal.log 2>&1 &
guest_pid=$!
for ((attempt = 0; attempt < 50; attempt++)); do
    if [[ -S volume.qmp ]]; then break; fi
    kill -0 "$guest_pid"
    sleep 0.1
done
{
    printf '%s\n' '{"execute":"qmp_capabilities"}' '{"execute":"cont"}'
    for ((pulse = 0; pulse < 125; pulse++)); do
        if grep -Fq 'ambiguous or non-Uke partition: metadata' android-refusal.log; then break; fi
        printf '%s\n' '{"execute":"system_powerdown","id":"volume-up"}'
        sleep 0.1
    done
} | socat -t 1 - UNIX-CONNECT:volume.qmp > volume-qmp.log
jq -es 'any(.[]; .id == "volume-up" and has("return"))' volume-qmp.log > /dev/null
grep -Fq 'ambiguous or non-Uke partition: metadata' android-refusal.log
if grep -Fq 'handing PID 1 to' android-refusal.log; then
    echo 'Refused Android boot unexpectedly reached an OS handoff' >&2
    exit 1
fi
stop_guest
sha256sum -c boot.sha256 kernel.sha256
