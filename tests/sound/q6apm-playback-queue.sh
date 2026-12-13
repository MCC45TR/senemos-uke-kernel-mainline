#!/usr/bin/env bash
set -euo pipefail

test ! -e /etc/senemos/kernel-update.conf
source_file=${1:?Expected prepared q6apm-dai.c}
tests=$(dirname -- "$(realpath "$0")")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
ulimit -c 0

awk '/^static int q6apm_dai_ack\(/ { copy = 1 }
     copy { print }
     copy && /^}/ { found++; exit }
     END { if (found != 1) exit 1 }' "$source_file" > "$work/q6apm-playback-ack.inc"

flags=(-std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-omit-frame-pointer)
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all)
fi
"${CC:-cc}" "${flags[@]}" -I "$work" "$tests/sound/q6apm-playback-queue.c" -o "$work/check"
timeout -k 1s 10s "$work/check"
