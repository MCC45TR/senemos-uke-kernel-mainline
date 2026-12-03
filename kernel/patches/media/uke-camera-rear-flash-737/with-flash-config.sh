#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
script=$tree/native-generated/camera-streams/camera-stream-config.sh
(cd "$tree"; sha256sum --strict -c "$assets/config-preimage.sha256")
backup=$(mktemp "$script.saved.XXXXXXXX")
cp -p -- "$script" "$backup"
restore() {
    local status=$?
    trap - EXIT
    if ! mv -T -- "$backup" "$script"; then
        printf 'Camera configuration restoration failed at %s\n' "$backup" >&2
        exit 44
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp -- "$assets/camera-stream-flash-config.sh" "$script"
"$@"
