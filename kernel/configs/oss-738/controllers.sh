#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Extend the last production config transform, checking the exact inverse.
set -Eeuo pipefail
export LC_ALL=C
dir=$(cd -- "$(dirname -- "$0")" && pwd -P)
parent=$dir/prepare-android-device-mapper-axion.sh
project() {
    awk '
        function key(line) {sub(/^# /, "", line); sub(/[= ].*/, "", line); return line}
        FILENAME==ARGV[1] || FILENAME==ARGV[2] {
            name=key($0)
            if (name in wanted) exit 1
            wanted[name]=$0
            next
        }
        {
            name=key($0)
            if (!(name in wanted)) {print; next}
            if (seen[name]++ || $0!=wanted[name]) exit 1
            if (name ~ /^CONFIG_(JOYSTICK_.*|(PLAYSTATION|SONY|NINTENDO)_FF)$/) next
            print "# " name " is not set"
        }
        END {for (name in wanted) if (seen[name]!=1) exit 1}
    ' "$dir/controllers.config" "$dir/inactive.config" "$1"
}
if [[ $# == 2 ]]; then
    case $1 in
        --project-controllers) project "$2"; exit ;;
        --verify) project "$2" >/dev/null; exec bash "$parent" --verify "$2" ;;
        --project) project "$2" | bash "$parent" --project /dev/stdin; exit ;;
    esac
fi
(( $# >= 2 ))
tree=$(realpath -e -- "$1")
out=$(realpath -e -- "$2")
shift 2
cfg=$out/.config
tmp=$(mktemp -d "$out/.controllers.XXXXXXXX")
cp -p -- "$cfg" "$tmp/original"
restore() {
    local rc=$?
    trap - EXIT
    if ((rc)); then cp -p -- "$tmp/original" "$cfg" || exit 45; fi
    rm -rf -- "$tmp"
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
if grep -Fxq CONFIG_JOYSTICK_XPAD=m "$cfg"; then
    project "$cfg" >/dev/null
    bash "$parent" --verify "$cfg"
    exit
fi
bash "$parent" "$tree" "$out" "$@"
cp -p -- "$cfg" "$tmp/parent"
args=()
while IFS='=' read -r symbol value; do
    case $value in
        y) args+=(--enable "${symbol#CONFIG_}") ;;
        m) args+=(--module "${symbol#CONFIG_}") ;;
        *) exit 2 ;;
    esac
done < "$dir/controllers.config"
bash "$tree/scripts/config" --file "$cfg" "${args[@]}"
make -s -C "$tree" O="$out" "$@" olddefconfig
project "$cfg" | cmp -- "$tmp/parent" -
bash "$parent" --verify "$cfg"
