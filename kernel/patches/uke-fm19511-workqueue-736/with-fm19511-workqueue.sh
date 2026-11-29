#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
cd -- "$1"
shift
(( $# > 0 ))
patch=$assets/0001-nfc-fm19511-use-the-percpu-system-workqueue.patch
source=drivers/misc/fm19511-uke.c
before=7541575884dde137b7c5d127c53501fe50e33e4e7fa9292f6211577794e0740f
after=35b975e9b47cf397c463d3bb7223d9c2c55a8d28c6c6126d3a37f357a57bbf2c
checksum() {
    printf '%s  %s\n' "$1" "$source" | sha256sum --strict --status --check
}
if checksum "$after"; then
    exec "$@"
fi
checksum "$before"
git apply --check --whitespace=error-all "$patch"
git apply --whitespace=error-all "$patch"
restore() {
    local status=$?
    trap - EXIT
    if ! git apply --reverse --check "$patch" ||
       ! git apply --reverse "$patch" || ! checksum "$before"; then
        printf '%s\n' 'Unable to restore the FM19511 source.' >&2
        status=1
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
checksum "$after"
"$@"
