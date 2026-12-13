#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 1 ]]
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
kernel=$(realpath -e -- "$1")
scratch=$(mktemp -d)
cleanup() {
    if [[ -e "$scratch/driver-test.inc" ]]; then unlink -- "$scratch/driver-test.inc"; fi
    if [[ -e "$scratch/fixture" ]]; then unlink -- "$scratch/fixture"; fi
    rmdir -- "$scratch"
}
trap cleanup EXIT

cd "$kernel"
sha256sum --check --strict "$assets/post.sha256"
sed '/^#include /d' drivers/soc/qcom/pmic_pdcharger_ulog.c > "$scratch/driver-test.inc"
"${CC:-cc}" -I"$scratch" -std=gnu11 -Wall -Wextra -Werror \
    -Wno-unused-parameter -Wno-pointer-sign -Wno-sign-compare -O1 -g \
    -fsanitize=address,undefined "$assets/fixture.c" -o "$scratch/fixture"
"$scratch/fixture"
