#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply after the device-mapper and gamepad transforms, never to a pinned seed.
set -Eeuo pipefail
export LC_ALL=C
dir=$(dirname "$(realpath "$0")")
parent=$dir/prepare-android-device-mapper-controllers.sh
project() {
    awk '
        function key(line) {sub(/^# /, "", line); sub(/[= ].*/, "", line); return line}
        FILENAME == ARGV[1] {
            name=key($0)
            if (name in wanted) exit 1
            wanted[name]=$0
            next
        }
        FILENAME == ARGV[2] {
            name=key($0)
            if (!(name in wanted) || name in previous) exit 1
            previous[name]=$0
            next
        }
        {
            name=key($0)
            if (!(name in wanted)) {print; next}
            if (seen[name]++ || $0 != wanted[name]) exit 1
            if (name in previous) print previous[name]
        }
        END {for (name in wanted) if (seen[name]!=1) exit 1}
    ' "$dir/netd-after.config" "$dir/netd-before.config" "$1"
}
if [[ $# == 2 ]]; then
    case $1 in
        --verify) project "$2" >/dev/null; exec bash "$parent" --verify "$2" ;;
        --project) project "$2" | bash "$parent" --project /dev/stdin; exit ;;
        --project-controllers) project "$2" | bash "$parent" --project-controllers /dev/stdin; exit ;;
    esac
fi
(( $# >= 2 ))
tree=$(realpath -e -- "$1")
out=$(realpath -e -- "$2")
shift 2
cfg=$out/.config
[[ -f $cfg && ! -L $cfg ]]
if grep -Fxq CONFIG_XFRM_INTERFACE=y "$cfg"; then
    project "$cfg" >/dev/null
    exec bash "$parent" --verify "$cfg"
fi
tmp=$(mktemp -d "$out/.netd.XXXXXXXX")
cp -p "$cfg" "$tmp/original"
restore() {
    local rc=$?
    trap - EXIT
    if ((rc)); then cp -p "$tmp/original" "$cfg" || exit 45; fi
    rm -f "$tmp/original" "$tmp/parent"
    rmdir "$tmp"
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
bash "$parent" "$tree" "$out" "$@"
cp -p "$cfg" "$tmp/parent"
args=()
while IFS='=' read -r symbol value; do
    [[ $symbol == CONFIG_* ]] || continue
    [[ $value == y || $value == m ]]
    args+=(--set-val "${symbol#CONFIG_}" "$value")
done < "$dir/waydroid-network.config"
bash "$tree/scripts/config" --file "$cfg" "${args[@]}"
make -s -C "$tree" O="$out" "$@" olddefconfig
project "$cfg" | cmp "$tmp/parent" -
bash "$parent" --verify "$cfg"
