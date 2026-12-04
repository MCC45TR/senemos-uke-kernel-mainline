#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run only with a stock x86_64 kernel that accepts an external initramfs.
# QEMU_ROOT is an extracted QEMU installation with SeaBIOS.
# The stall case observes ten seconds. Use a zero-delay kernel to test an
# orderly shutdown hang without a configured emergency fallback. Optional
# --storage adds two trials with disposable UAS disks and the running kernel's
# matching installed modules.
set -Eeuo pipefail
umask 077
export LC_ALL=C

if [[ $# -lt 5 || $# -gt 6 || ! $2 =~ ^[0-9a-f]{64}$ || ( $# == 6 && $6 != --storage ) ]]; then
    printf 'Usage: %s KERNEL SHA256 QEMU_ROOT IASL NEW_OUTPUT_DIRECTORY [--storage]\n' "$0" >&2
    exit 64
fi
source=$(dirname -- "$(realpath -- "$0")")
kernel=$(realpath -e "$1")
qemu=$(realpath -e "$3")
iasl=$(realpath -e "$4")
out=$(realpath -m "$5")
mkdir -- "$out"
cd "$out"

printf '%s  %s\n' "$2" "$kernel" | sha256sum -c --strict > kernel-verification.log
mkdir -p guest/{dev,proc,sys,sbin}
copy_binary() {
    local path=$1 target=$2 dep
    install -Dpm755 "$path" "guest$target"
    while IFS= read -r dep; do
        [[ -e guest$dep ]] || install -Dpm755 "$dep" "guest$dep"
    done < <(ldd "$path" | awk '$1 ~ /^\// {print $1} $3 ~ /^\// {print $3}')
}

for binary in bash mount cat sleep genl jq; do
    copy_binary "$(command -v "$binary")" "/usr/bin/$binary"
done
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$source/guest-poweroff.c" -o fixture-poweroff
copy_binary "$out/fixture-poweroff" /usr/bin/fixture-poweroff
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$source/guest-trip-listener.c" -o fixture-thermal-trip
copy_binary "$out/fixture-thermal-trip" /usr/bin/fixture-thermal-trip
install -m755 "$source/guest-init" guest/init
install -m755 "$source/guest-orderly-poweroff" guest/sbin/poweroff
if [[ ${6:-} == --storage ]]; then
    cmp "$kernel" "/lib/modules/$(uname -r)/vmlinuz"
    mkdir guest/workspace
    install -m644 "$source/guest-storage" guest/usr/bin/fixture-storage
    for binary in grep insmod readlink sync umount; do
        copy_binary "$(command -v "$binary")" "/usr/bin/$binary"
    done
    modules=$(modprobe --show-depends -a xhci_pci uas btrfs)
    awk '$1 == "insmod" && !seen[$2]++ {print $2}' <<< "$modules" > guest/fixture-modules
    while IFS= read -r module; do
        install -Dpm644 "$module" "guest$module"
        sha256sum "$module"
    done < guest/fixture-modules > storage-modules.sha256
    mkdir storage-seed
    awk 'BEGIN {for (line=0; line<4096; line++) printf "protected fixture record %08d\n", line}' > storage-seed/protected.txt
    truncate -s 256M storage.seed
    mkfs.btrfs -q -m single -d single -r storage-seed storage.seed
fi
(cd guest && find . -print0 | sort -z | cpio --null --quiet -o -H newc -R 0:0 | gzip -1) > guest-initrd.cpio.gz

"$iasl" -p stable "$source/sensor.asl" > stable.iasl.log
"$iasl" -D CROSS_TRIP -p rising "$source/sensor.asl" > rising.iasl.log
"$iasl" -D LOSE_SENSOR -p sensor-loss "$source/sensor.asl" > sensor-loss.iasl.log
"$iasl" -D PASSIVE_WARNING -p warning "$source/sensor.asl" > warning.iasl.log

run() {
    local mode=$1 table=$2
    shift 2
    LD_LIBRARY_PATH="$qemu/usr/lib64" timeout -k 3s 35s "$qemu/usr/bin/qemu-system-x86_64" \
        -nodefaults -machine q35,accel=kvm -cpu host -smp 1 -m 384 \
        -display none -serial stdio -monitor none -nic none -no-reboot \
        -L "$qemu/usr/share/qemu" -bios "$qemu/usr/share/seabios/bios-256k.bin" \
        -acpitable "file=$out/$table.aml" -kernel "$kernel" -initrd "$out/guest-initrd.cpio.gz" \
        -append "console=ttyS0 panic=1 loglevel=5 uke_thermal_fixture=1 thermal_lab=$mode" \
        "$@" </dev/null > "$mode.serial" 2> "$mode.qemu.stderr"
    tr -d '\r' < "$mode.serial" |
        awk '/THERMAL_LAB|thermal.*critical|HARDWARE PROTECTION|Power down/ {print; next}
            /AE_AML_DIVIDE_BY_ZERO/ && ++errors == 1' > "$mode.milestones"
    grep -Fq "THERMAL_LAB_READY mode=$mode" "$mode.milestones"
    grep -Fq 'reboot: Power down' "$mode.milestones"
    if grep -Eq 'THERMAL_LAB_(FIXTURE_FAILURE|INVALID_MODE|CRITICAL_TIMEOUT)' "$mode.milestones"; then return 1; fi
}
run below stable
run critical rising
run stall rising
run sensor-loss sensor-loss
run passive-warning warning

grep -Fxq THERMAL_LAB_BELOW_OK below.milestones
for mode in below sensor-loss; do
    if grep -Eq 'HARDWARE PROTECTION|THERMAL_LAB_ORDERLY_HELPER' "$mode.milestones"; then exit 1; fi
done
for mode in critical stall passive-warning; do
    grep -Fq 'HARDWARE PROTECTION shutdown (Temperature too high)' "$mode.milestones"
    test "$(grep -Fxc THERMAL_LAB_ORDERLY_HELPER "$mode.milestones")" = 1
done
grep -Fxq THERMAL_LAB_ORDERLY_ACCEPTED critical.milestones
if grep -Fxq THERMAL_LAB_CLEANUP critical.milestones; then exit 1; fi
grep -Fxq THERMAL_LAB_HELPER_STALLED stall.milestones
awk '/THERMAL_LAB_ALARM_STALLED_AT/{start=$2}
     /THERMAL_LAB_STALL_ALIVE/{seen=1; if ($2-start<9.9) exit 1}
     END{if(!seen || start=="")exit 1}' stall.milestones
grep -Fq AE_AML_DIVIDE_BY_ZERO sensor-loss.milestones
grep -Fq 'THERMAL_LAB_SENSOR_AFTER_FAULT unavailable' sensor-loss.milestones
# The passive event must arrive while its reported sample is still below critical.
awk '/THERMAL_LAB_READY/{split($4,trip,"=");limit=trip[2]+0}
     /THERMAL_LAB_PASSIVE_LISTENING/{listening=NR}
     /THERMAL_LAB_PASSIVE_UP/{warning=NR;split($3,sample,"=");temperature=sample[2]+0}
     /HARDWARE PROTECTION shutdown/{critical=NR}
     /THERMAL_LAB_ORDERLY_ACCEPTED/{closed=NR}
     END {exit !(listening && listening<warning && warning<critical && critical<closed && temperature>0 && temperature<limit)}' passive-warning.milestones
cat below.milestones critical.milestones stall.milestones sensor-loss.milestones passive-warning.milestones

verify_storage() {
    local mode=$1
    awk -v mode="$mode" '
        /THERMAL_LAB_READY/ { split($4, trip, "="); limit=trip[2]+0 }
        /THERMAL_LAB_STORAGE_MOUNTED_UAS/ { mounted=NR }
        /THERMAL_LAB_STORAGE_WRITER_READY/ { ready=NR }
        /THERMAL_LAB_PASSIVE_LISTENING/ { listening=NR }
        /THERMAL_LAB_PASSIVE_UP/ { warning=NR; split($3, sample, "="); temperature=sample[2]+0 }
        /THERMAL_LAB_STORAGE_BUSY_TEST/ { busy=NR }
        /THERMAL_LAB_STORAGE_BUSY_REFUSED/ { refused=NR }
        /THERMAL_LAB_STORAGE_WRITER_CLOSED/ { closed=NR }
        /THERMAL_LAB_STORAGE_UNMOUNTED/ { unmounted=NR }
        /HARDWARE PROTECTION shutdown/ { critical=NR }
        /THERMAL_LAB_ORDERLY_ACCEPTED/ { accepted=NR }
        END {
            if (!(0<mounted && mounted<ready && ready<listening && listening<warning &&
                  warning<closed && closed<unmounted && unmounted<critical && critical<accepted)) exit 1
            if (!(0<temperature && temperature<limit)) exit 1
            if (mode == "storage-busy" && !(warning<busy && busy<refused && refused<closed)) exit 1
            if (mode == "storage-drain" && (busy || refused)) exit 1
        }' "$mode.milestones"

    btrfs check --readonly --check-data-csum "$mode.raw" > "$mode.btrfs-check.log" 2>&1
    mkdir "$mode.restore"
    btrfs restore "$mode.raw" "$mode.restore" > "$mode.btrfs-restore.log" 2>&1
    cmp storage-seed/protected.txt "$mode.restore/protected.txt"
    awk '
        /^durable fixture record [0-9]+ 0+$/ && !closed && $4 == count+1 && length($5) == 8192 {
            count++
            next
        }
        /^gracefully closed at [0-9]+$/ && !closed && count && $4 == count { closed=1; next }
        { invalid=1; exit }
        END { if (invalid || !closed) exit 1; print count }' "$mode.restore/stream.txt" > "$mode.closed-records"
    cat "$mode.milestones"
}

if [[ ${6:-} == --storage ]]; then
    for mode in storage-drain storage-busy; do
        cp --reflink=auto --sparse=always storage.seed "$mode.raw"
        run "$mode" warning \
            -device qemu-xhci,id=xhci -device usb-uas,id=uas0,bus=xhci.0 \
            -drive "if=none,id=usbdrive,format=raw,file=$out/$mode.raw" \
            -device scsi-hd,bus=uas0.0,drive=usbdrive
        verify_storage "$mode"
    done
fi
