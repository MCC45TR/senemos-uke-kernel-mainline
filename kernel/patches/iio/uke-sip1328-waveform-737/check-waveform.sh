#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 && -d $1 ]]
src="$(realpath -- "$1")/drivers/iio/common/uke-ssc"
here=$(cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
awk '/^union ssc_flicker_wave_scan \{/{copy=1} copy{print} copy&&/^};/{exit}' \
    "$src/uke-ssc-iio.c" > "$work/waveform-scan.inc"
awk '/^static void ssc_publish_flicker_wave\(/{copy=1} copy{print} copy&&/^}/{exit}' \
    "$src/uke-ssc-iio.c" > "$work/waveform-publish.inc"
for fixture in parser-fixture waveform-publish; do
    "${HOSTCC:-cc}" -Wall -Wextra -Werror -std=gnu11 -O2 \
        -I"$here/tests/include" -I"$work" -I"$src" \
        "$src/uke-ssc-protocol.c" "$here/tests/$fixture.c" -o "$work/$fixture"
    "$work/$fixture"
done
