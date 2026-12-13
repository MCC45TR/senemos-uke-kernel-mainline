#!/usr/bin/bash
# Exercise the shipped ALSA stereo route against a file PCM on the build host.
set -euo pipefail

config=${1:?Path to Speaker-PCM.conf with native format negotiation}
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT

# Replace the kernel PCM with an isolated sink and verify its complete input.
cat "$config" > "$work/alsa.conf"
cat >> "$work/alsa.conf" <<EOF
pcm.hw {
    @args [ CARD DEV ]
    @args.CARD.type string
    @args.DEV.type string
    type file
    slave.pcm { type null }
    file "$work/output.raw"
    format raw
}
EOF

check_format() {
    local format=$1 left=$2 right=$3 quiet=$4
    local i actual_bytes expected_bytes bytes_per_sample
    # Each block is an exact ALSA period. The sides carry different samples,
    # alternate with silence and never depend on amplitude normalization.
    for ((i = 0; i < 64; i++)); do
        printf '%b%b%b%b' "$left" "$quiet" "$quiet" "$right"
    done > "$work/input.raw"
    for ((i = 0; i < 64; i++)); do
        printf '%b%b%b%b%b%b%b%b' \
            "$left" "$quiet" "$left" "$quiet" "$quiet" "$right" "$quiet" "$right"
    done > "$work/expected.raw"
    ALSA_CONFIG_PATH="$work/alsa.conf" aplay -q -D uke_speaker_stereo:UkeFixture \
        -r 48000 -c 2 -f "$format" -t raw --buffer-size=128 --period-size=64 "$work/input.raw"
    expected_bytes=$(wc -c < "$work/expected.raw")
    actual_bytes=$(wc -c < "$work/output.raw")
    bytes_per_sample=$(printf '%b' "$quiet" | wc -c)
    cmp -n "$expected_bytes" "$work/expected.raw" "$work/output.raw"
    # aplay can pad the write that observes EOF with one silent period.
    ((actual_bytes >= expected_bytes && actual_bytes <= expected_bytes + 64 * 4 * bytes_per_sample))
    tail -c "+$((expected_bytes + 1))" "$work/output.raw" |
        cmp - <(head -c "$((actual_bytes - expected_bytes))" /dev/zero)
    printf '%s stereo route preserves separate left and right samples at unity.\n' "$format"
}

check_format S16_LE '\0001\0200' '\0376\0177' '\0000\0000'
check_format S24_LE '\0001\0000\0200\0377' '\0376\0377\0177\0000' '\0000\0000\0000\0000'
check_format S32_LE '\0001\0001\0000\0200' '\0376\0377\0377\0177' '\0000\0000\0000\0000'
