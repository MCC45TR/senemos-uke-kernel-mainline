#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the observed-field parser and digest comparison on a disposable
# two-image fixture. No image or signing material is exported.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 ]] || { echo "Usage: ${0##*/} AVBTOOL STOCK_ROOT STOCK_CHILD" >&2; exit 2; }
tool=$(realpath -e -- "$1")
stock=$(realpath -e -- "$2")
child=$(realpath -e -- "$3")
here=$(realpath -e -- "$(dirname -- "$0")/../../boot/image")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
filter() { awk -f "$here/axion-avb-fields.awk" cmdline bootconfig > fields; }
check() { bash "$here/verify-axion-avb-handoff.sh" "$tool" . "$@" fields; }
reject() {
    local stage=$1
    shift
    if check "$@" > log 2>&1; then echo "Unexpected acceptance at $stage" >&2; exit 1; fi
    grep -Fxq "AxionOS AVB handoff rejected at $stage" log || { cat log >&2; exit 1; }
}
[[ $(digest "$stock") == "$(jq -er '.files["vbmeta.img"]' "$here/../../kernel/patches/boot/uke-axion-memory-738/axion-uke-20261208-gms.json")" ]]
[[ $(digest "$child") == 599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be ]]
cp -- "$stock" vbmeta.img
cp -- "$child" vbmeta_system.img
: > fields
reject flags "$(digest vbmeta.img)" "$(digest vbmeta_system.img)" "$(digest vbmeta.img)" "$(digest vbmeta_system.img)" _a
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out ephemeral.pem 2>key.log
"$tool" extract_public_key --key ephemeral.pem --output key
key=$(digest key)
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out child.pem 2>child.log
"$tool" extract_public_key --key child.pem --output child-key
child_pin=$(digest child-key)
make_image() {
    local file=$1 pem=ephemeral.pem
    if [[ $file == vbmeta_system.img ]]; then pem=child.pem; fi
    shift
    "$tool" make_vbmeta_image --output "$file" --algorithm SHA256_RSA4096 --key "$pem" \
        --padding_size 4096 "$@"
}
make_image vbmeta_system.img --rollback_index 1 --include_descriptors_from_image "$child"
make_image vbmeta.img --chain_partition vbmeta_system:1:child-key --include_descriptors_from_image "$stock"
reject chain "$(digest vbmeta.img)" "$(digest vbmeta_system.img)" "$key" "$child_pin" _b
"$tool" make_vbmeta_image --algorithm NONE --chain_partition vbmeta_system:1:child-key --output replacement
make_image vbmeta.img --include_descriptors_from_image "$stock" --include_descriptors_from_image replacement
pins=("$(digest vbmeta.img)" "$(digest vbmeta_system.img)" "$key" "$child_pin")
hash=$("$tool" calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256)
size=0
for f in vbmeta.img vbmeta_system.img; do
    n=$("$tool" info_image --image "$f" | awk '/ Block:/{s+=$3} END{print s}')
    size=$((size+n))
done
printf 'quiet androidboot.slot_suffix=_b androidboot.serialno=omit androidboot.vbmeta.size=%s\n' "$size" > cmdline
cat > bootconfig <<EOF
androidboot.vbmeta.hash_alg = "sha256"
androidboot.vbmeta.digest = "$hash"
androidboot.verifiedbootstate = "orange"
androidboot.veritymode = "enforcing"
androidboot.vbmeta.device_state = "unlocked"
androidboot.unrelated = "omit"
EOF
filter
[[ $(wc -l < fields) == 7 ]]
if grep -q omit fields; then exit 1; fi
check "${pins[@]}" _b | jq -e --arg hash "$hash" --argjson size "$size" \
    '.vbmeta_digest==$hash and .vbmeta_size==$size and .slot_suffix=="_b"' >/dev/null
printf 'androidboot.vbmeta.public_key_digest = "%s"\n' "$key" >> bootconfig
filter
check "${pins[@]}" _b > /dev/null
reject identity "${pins[1]}" "${pins[0]}" "$key" "$child_pin" _b
reject key "${pins[0]}" "${pins[1]}" "$hash" "$child_pin" _b
reject key "${pins[0]}" "${pins[1]}" "$key" "$key" _b
reject observation "${pins[@]}" _a
cp vbmeta.img good-root
dd if=/dev/zero of=vbmeta.img bs=1 seek=288 count=512 conv=notrunc status=none
reject signature "$(digest vbmeta.img)" "${pins[1]}" "$key" "$child_pin" _b
cp good-root vbmeta.img
cp child-key wrong-key
dd if=/dev/zero of=wrong-key bs=1 seek=8 count=512 conv=notrunc status=none
"$tool" make_vbmeta_image --algorithm NONE --chain_partition vbmeta_system:1:wrong-key --output replacement
make_image vbmeta.img --include_descriptors_from_image "$stock" --include_descriptors_from_image replacement
reject chain "$(digest vbmeta.img)" "${pins[1]}" "$key" "$child_pin" _b
cp good-root vbmeta.img
cp fields good
for expr in "/[.]digest=/d" "s/$hash/$key/" "s/size=$size/size=12288/" 's/sha256/sha512/' \
    's/unlocked/locked/' 's/orange/green/' 's/enforcing/disabled/' "s/$key/$hash/"; do
    sed "$expr" good > fields
    reject observation "${pins[@]}" _b
done
cp bootconfig base
for bad in 'slot_suffix = "_a"' 'slot_suffix = "_b"' 'veritymode = "enforcing", "disabled"'; do
    { cat base; printf 'androidboot.%s\n' "$bad"; } > bootconfig
    if filter || [[ -s fields ]]; then exit 1; fi
done
printf '%s\n' 'Verified two offline AVB observations and rejected 19 invalid controls'
