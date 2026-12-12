#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the ARM64 wire format used by ukectl firmware cdsp-probe.
set -Eeuo pipefail
if (( $# != 1 )); then
    echo "usage: $0 linux-source" >&2
    exit 2
fi
root=$(realpath -e -- "$1")
arch="$root/arch/arm64/include/uapi"
uapi="$root/include/uapi"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir "$tmp/asm"
# Match headers_install on trees that include kernel-only definitions.
mkdir "$tmp/linux"
sed -E '/^#include <linux\/compiler(_types)?[.]h>$/d' "$uapi/linux/stddef.h" >"$tmp/linux/stddef.h"
# Supply only the generic wrappers Kbuild would generate for ARM64.
for hdr in ioctl.h types.h; do
    if [[ ! -f $arch/asm/$hdr ]]; then
        grep -Fxq "mandatory-y += $hdr" "$uapi/asm-generic/Kbuild"
        printf '#include <asm-generic/%s>\n' "$hdr" >"$tmp/asm/$hdr"
    fi
done
clang --target=aarch64-linux-gnu -nostdinc -std=gnu11 -fsyntax-only \
    -Wall -Werror -D__EXPORTED_HEADERS__ -I"$arch" -I"$tmp" -I"$uapi" -x c - <<'C'
#include <asm/ioctl.h>
#include <misc/fastrpc.h>
typedef struct fastrpc_ioctl_capability Request;
/* The first word was a domain on older trees and is unused on mainline. */
_Static_assert(sizeof(Request) == 28, "capability size");
_Static_assert(_Alignof(Request) == 4, "capability alignment");
_Static_assert(__builtin_offsetof(Request, attribute_id) == 4, "attribute offset");
_Static_assert(__builtin_offsetof(Request, capability) == 8, "reply offset");
_Static_assert(__builtin_offsetof(Request, reserved) == 12, "reserved offset");
_Static_assert(sizeof(((Request *)0)->reserved) == 16, "reserved size");
_Static_assert(FASTRPC_IOCTL_GET_DSP_INFO == 0xc01c520dUL, "ukectl ioctl number");
C
echo 'PASS ARM64 GET_DSP_INFO layout and request number'
