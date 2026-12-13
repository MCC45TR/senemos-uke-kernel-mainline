#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 4 || ! -s $1 || ! -s $2 || ! -s $3 || ! $4 =~ ^7\.3\.6-[0-9]+-(kvm|unstable)$ ]]; then
    echo 'Usage: verify-uke-el2-embedded-initramfs.sh IMAGE SYSTEM_MAP INITRAMFS RELEASE' >&2
    exit 64
fi
image=$1 map=$2 archive=$3 release=$4

symbol() {
    awk -v name="$1" '$3 == name { address=$1; found++ }
        END { if (found != 1) exit 1; print address }' "$map"
}

text_address=$(symbol _text)
archive_address=$(symbol __initramfs_start)
size_address=$(symbol __initramfs_size)
for address in "$text_address" "$archive_address" "$size_address"; do
    [[ $address =~ ^[0-9a-f]{16}$ ]]
done
archive_offset=$((16#$archive_address - 16#$text_address))
size_offset=$((16#$size_address - 16#$text_address))
image_bytes=$(stat -c %s -- "$image")
archive_bytes=$(stat -c %s -- "$archive")
if (( archive_offset < 64 || archive_offset > image_bytes - archive_bytes ||
      size_offset < archive_offset + archive_bytes || size_offset > image_bytes - 8 )); then
    echo 'The embedded initramfs symbols fall outside the valid Image layout' >&2
    exit 65
fi
test "$(od -An -j 56 -N 4 -t x1 -- "$image" | tr -d '[:space:]')" = 41524d64
embedded_bytes=$(od -An -j "$size_offset" -N 8 -t u8 --endian=little -- "$image" | tr -d '[:space:]')
if [[ $embedded_bytes != "$archive_bytes" ]] ||
    ! cmp --quiet -n "$archive_bytes" -i "$archive_offset:0" -- "$image" "$archive"; then
    echo 'The packaged initramfs differs from the initramfs embedded in Image' >&2
    exit 65
fi

if [[ $release == 7.3.6-310[34]-kvm ]]; then
    members=$(gzip -dc -- "$archive" | cpio -it --quiet)
    [[ $members == $'dev\ndev/console\ndev/tty0\nproc\nsys\ninit' ]]
    printf 'Embedded diskless recorder initramfs verified: %s\n' "$release"
    exit 0
fi

gzip -dc -- "$archive" | cpio -it --quiet | awk -v root="usr/lib/modules/$release" '
    { sub(/^\.\//, "") }
    /^usr\/lib\/modules\// && $0 != root && index($0, root "/") != 1 { wrong_abi=1 }
    index($0, root "/kernel/") == 1 && /\.ko(\.zst)?$/ { modules++ }
    END {
        if (wrong_abi || !modules) {
            print "Missing or mismatched embedded initramfs module ABI: " root > "/dev/stderr"
            exit 65
        }
        printf "Embedded initramfs module ABI verified: %s (%d modules)\n", root, modules
    }
'
