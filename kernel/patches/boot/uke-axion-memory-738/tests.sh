#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run in the producing kernel build against its Linux UAPI.
set -Eeuo pipefail
[[ $# == 1 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
bash "$here/check-binder.sh" "$1" --check-uapi
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
install -Dm644 "$1/include/uapi/linux/fscrypt.h" "$work/linux/fscrypt.h"
gcc -std=gnu11 -Wall -Wextra -Werror -O2 -I"$work" "$here/vold-test.c" -o "$work/vold-test"
"$work/vold-test"
g++ -std=c++20 -Wall -Wextra -Werror -O2 "$here/runtime-test.cpp" -o "$work/runtime-test"
"$work/runtime-test"
