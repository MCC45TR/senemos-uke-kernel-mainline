#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

metadata=0
if [[ ${1:-} == --with-metadata ]]; then
    metadata=1
    shift
fi
usb_log=0
if [[ ${1:-} == --first-boot-usb && $# -ge 3 ]]; then
    usb_log=1
    busybox=$(realpath -e -- "$2")
    adsp_manifest=$(realpath -e -- "$3")
    shift 3
fi
if [[ $# != 4 ]]; then
    printf 'Usage: %s [--with-metadata] [--first-boot-usb STATIC_ARM64_BUSYBOX ADSP_MANIFEST] VERIFIED_KERNEL_EXPORT EARLY_MODULE_NAMES MICA_FSTAB NEW_RAMDISK\n' "$0" >&2
    exit 64
fi

fstab=$(realpath -e -- "$3")
output=$(realpath -m -- "$4")
[[ ! -e $output && ! -L $output ]]
image_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d "${output%/*}/gbos-ramdisk.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT

# Stage the read-only logical mounts and, for data trials, existing metadata.
awk -v metadata="$metadata" '
    BEGIN {
        count = split("system vendor system_dlkm product system_ext vendor_dlkm", names)
        for (i = 1; i <= count; i++) logical[names[i]] = 1
    }
    $1 in logical && $3 == "erofs" {
        if (NF != 5 || $2 != "/" $1 || $4 != "ro" ||
            $5 != "wait,logical,first_stage_mount,slotselect,avb=vbmeta" ||
            ++seen[$1] != 1) {
            printf "Unexpected Mica logical fstab entry for %s\n", $1 > "/dev/stderr"
            invalid = 1
            next
        }
        print $1, $2, $3, $4, $5
    }
    metadata && $2 == "/metadata" {
        if (NF != 5 || $1 != "/dev/block/by-name/metadata" || $3 != "ext4" ||
            $4 != "noatime,nosuid,nodev,discard,data=journal,commit=1" ||
            $5 != "wait,formattable,first_stage_mount,check" || ++metadata_seen != 1) {
            print "Unexpected Mica metadata fstab entry" > "/dev/stderr"
            invalid = 1
            next
        }
        print $1, $2, $3, $4, "wait,first_stage_mount,check"
    }
    END {
        for (i = 1; i <= count; i++) {
            if (seen[names[i]] != 1) {
                printf "Missing or duplicate Mica EROFS entry for %s\n", names[i] > "/dev/stderr"
                invalid = 1
            }
        }
        if (metadata && metadata_seen != 1) {
            print "Missing or duplicate Mica metadata entry" > "/dev/stderr"
            invalid = 1
        }
        exit invalid
    }
' "$fstab" > "$work/fstab.android-desktop"
bash "$image_dir/stage-googlebookos-modules.sh" "$1" "$2" "$work/ramdisk"
install -Dm644 "$work/fstab.android-desktop" \
    "$work/ramdisk/first_stage_ramdisk/fstab.android-desktop"

if (( usb_log )); then
    bash "$image_dir/stage-googlebookos-ram-probe.sh" "$1" "$busybox" "$work/usb" "$adsp_manifest"
    mkdir "$work/usb-files"
    (cd "$work/usb-files"; gzip -dc "$work/usb/probe-ramdisk.cpio.gz" | cpio -id --quiet --no-absolute-filenames)
    mv -- "$work/usb-files/gbos" "$work/ramdisk/gbos"
    rm -- "$work/ramdisk/gbos/init"
    install -m755 "$image_dir/googlebookos-first-boot-init.sh" "$work/ramdisk/gbos/first-boot-init"
    install -m644 "$image_dir/googlebookos-first-boot-capture.sh" "$work/ramdisk/gbos/usb-capture"
    install -m644 "$image_dir/googlebookos-usb-role.sh" "$work/ramdisk/gbos/usb-role"
fi

(
    cd "$work/ramdisk"
    find . -exec touch -h -d @0 -- {} +
    find . -print0 | sort -z | cpio --quiet -o -0 -H newc --owner=0:0 --reproducible
) | gzip -n > "$work/vendor-ramdisk.cpio.gz"
mv -T -- "$work/vendor-ramdisk.cpio.gz" "$output"
printf 'Packed the first-stage fstab and verified early modules in %s.\n' "$output"
