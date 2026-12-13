#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline descriptor fixtures only. No test key or synthetic root leaves tmp.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 || $# == 4 ]] || { echo "Usage: ${0##*/} AVBTOOL STOCK_VBMETA_SYSTEM [GMS_DIR NOVEMBER_DIR]" >&2; exit 2; }
if [[ $# == 4 ]]; then
    gms=$(realpath -e -- "$3")
    november=$(realpath -e -- "$4")
    package=$(realpath -e -- "$(dirname -- "$0")/../../packaging/rpm/kernel/prepare-axion-inputs.sh")
fi
tool=$(realpath -e -- "$1")
stock=$(realpath -e -- "$2")
check=$(realpath -e -- "$(dirname -- "$0")/../../boot/image/verify-axion-system-child.sh")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
[[ $(digest "$stock") == 599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be ]]
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out ephemeral.pem 2>key.log
"$tool" extract_public_key --key ephemeral.pem --output test.avbpubkey
key=$(digest test.avbpubkey)
root=$(printf 'test fixture' | sha256sum | cut -d ' ' -f1)
cp -- "$stock" descriptor-input
printf '%s' "$root" | xxd -r -p | dd of=descriptor-input bs=1 seek=1970 conv=notrunc status=none
make_child() {
    "$tool" make_vbmeta_image --output "$1" --algorithm SHA256_RSA4096 --key ephemeral.pem \
        --flags "$2" --padding_size 4096 --rollback_index "$3" --rollback_index_location 0 \
        --include_descriptors_from_image descriptor-input
}
reject() {
    local stage=$1
    shift
    if bash "$check" "$@" >log 2>&1; then echo "Unexpected acceptance at $stage" >&2; exit 1; fi
    grep -Fxq "AxionOS child verification failed at $stage" log || { cat log >&2; exit 1; }
}
make_child child 0 1
sha=$(digest child)
bash "$check" "$stock" child "$sha" "$key" "$root" | jq -e --arg sha "$sha" \
    '.scope=="signed-system-child-only" and .vbmeta_system_sha256==$sha' >/dev/null
reject identity "$stock" "$stock" "$(digest "$stock")" "$key" "$root"
reject identity child child "$sha" "$key" "$root"
reject key "$stock" child "$sha" "$sha" "$root"
reject descriptors "$stock" child "$sha" "$key" "$sha"
make_child flags 1 1
reject layout "$stock" flags "$(digest flags)" "$key" "$root"
make_child rollback 0 0
reject layout "$stock" rollback "$(digest rollback)" "$key" "$root"
cp child padding
printf x | dd of=padding bs=1 seek=4095 conv=notrunc status=none
reject padding "$stock" padding "$(digest padding)" "$key" "$root"
cp child damaged
dd if=/dev/zero of=damaged bs=1 seek=288 count=512 conv=notrunc status=none
reject signature "$stock" damaged "$(digest damaged)" "$key" "$root"
# Change a product property, then re-sign. The descriptor comparison must fail.
printf '15' | dd of=descriptor-input bs=1 seek=645 conv=notrunc status=none
make_child property 0 1
reject descriptors "$stock" property "$(digest property)" "$key" "$root"
printf '%s\n' 'Verified one offline AVB fixture and refused nine invalid combinations'
if [[ $# == 4 ]]; then
    for output in first repeat; do
        bash "$package" "$gms" child "$sha" "$key" "$root" "$output"
    done
    diff -qr first repeat
    mkdir readback
    tar -xJf first/*.tar.xz -C readback
    for f in fstab.qcom init_boot.img vbmeta_system.img; do cmp "$gms/$f" "readback/$f"; done
    cmp child readback/vbmeta_system.signed.img
    jq -e --arg child "$sha" --arg archive "$(digest first/*.tar.xz)" \
        '.vbmeta_system_sha256==$child and .source644_sha256==$archive' first/inputs.json >/dev/null
    if bash "$package" "$november" child "$sha" "$key" "$root" mixed 2>log; then exit 1; fi
    grep -Fq 'Unmatched Android input' log
    if bash "$package" "$gms" child "$sha" "$sha" "$root" mismatch 2>log; then exit 1; fi
    grep -Fq 'failed at key' log
    [[ ! -e mixed && ! -e mismatch ]]
    if bash "$package" "$gms" child "$sha" "$key" "$root" first; then exit 1; fi
    diff -qr first repeat
    echo 'Verified reproducible Source644, profile separation and overwrite refusal'
fi
