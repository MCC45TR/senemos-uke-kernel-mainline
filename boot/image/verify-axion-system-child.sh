#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only preflight for the December GMS system-only rebuild. The caller
# supplies independent pins for the signed child, AVB public key and verified
# system tree root. Full image, FEC and root-chain checks remain mandatory.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 5 ]]; then
    echo "Usage: ${0##*/} STOCK_CHILD SIGNED_CHILD CHILD_SHA256 AVBPUBKEY_SHA256 SYSTEM_VERITY_ROOT" >&2
    exit 2
fi
fail() { printf 'AxionOS child verification failed at %s\n' "$1" >&2; exit 1; }
for pin in "$3" "$4" "$5"; do [[ $pin =~ ^[0-9a-f]{64}$ && ! $pin =~ ^0+$ ]] || fail pins; done
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$here/../../kernel/patches/boot/uke-axion-memory-738/axion-uke-20261208-gms.json
stock=$(jq -er 'select(.profile_id=="axionos-2.9-20261208-gms-uke") | .files["vbmeta_system.img"]' "$profile")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
snapshot() {
    [[ -f $1 && ! -L $1 && $(stat -c %s -- "$1") == 4096 ]] || fail size
    head -c 4097 -- "$1" > "$tmp/$2"
    [[ $(stat -c %s "$tmp/$2") == 4096 ]] || fail snapshot
}
snapshot "$1" stock
snapshot "$2" signed
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
slice() { dd if="$1" skip="$2" count="$3" iflag=skip_bytes,count_bytes status=none; }
[[ $(digest stock) == "$stock" && $(digest signed) == "$3" && $3 != "$stock" ]] || fail identity

# Canonical avbtool SHA256_RSA4096 image. Check every range before use.
# The profile pins 1688 bytes of descriptors, rollback index 1 and flags 0.
words() { od -An -v --endian=big -tu"$1" -j"$2" -N"$3" signed | xargs; }
[[ $(head -c 4 signed) == AVB0 && $(words 4 4 28) == '1 0 0 576 0 2752 2' ]] || fail header
[[ $(words 8 32 96) == '0 32 32 512 1688 1032 2720 0 0 1688 1 0' ]] || fail layout
zeroes() {
    slice signed "$1" "$2" > block
    cmp -s -n "$2" block /dev/zero || fail padding
}
zeroes 176 80
zeroes 800 32
zeroes 3552 544
slice signed 2520 1032 > signing.avbpubkey
[[ $(digest signing.avbpubkey) == "$4" && $(words 4 2520 4) == 4096 ]] || fail key
modulus=$(slice signing.avbpubkey 8 512 | xxd -p -c512)
printf 'asn1=SEQUENCE:rsa\n[rsa]\nmodulus=INTEGER:0x%s\nexponent=INTEGER:65537\n' "$modulus" > rsa.cnf
openssl asn1parse -noout -genconf rsa.cnf -out rsa.der
openssl rsa -RSAPublicKey_in -inform DER -in rsa.der -pubout -out rsa.pem 2>/dev/null
{ slice signed 0 256; slice signed 832 2752; } > message
slice signed 256 32 > hash
openssl dgst -sha256 -binary message | cmp -s hash - || fail hash
slice signed 288 512 > signature
openssl dgst -sha256 -verify rsa.pem -signature signature message >/dev/null || fail signature

# In the pinned stock descriptor block only the system root may change.
# Require byte identity for product, system_ext, properties, salts, sizes,
# hash-tree geometry, flags, FEC parameters and descriptor ordering.
slice stock 576 1688 > expected
original=d611d0410b0b45ff2da4c26d2b0c406fd6a6061752d57f9f1e3e3c561d4163f8
[[ $(slice expected 1394 32 | xxd -p -c32) == "$original" && $5 != "$original" ]] || fail root
printf '%s' "$5" | xxd -r -p | dd of=expected bs=1 seek=1394 conv=notrunc status=none
slice signed 832 1688 | cmp -s expected - || fail descriptors
jq -n --arg stock "$stock" --arg signed "$3" --arg key "$4" --arg root "$5" \
    '{profile:"axionos-2.9-20261208-gms-uke",reference_vbmeta_system_sha256:$stock,
      vbmeta_system_sha256:$signed,avbpubkey_sha256:$key,system_verity_root:$root,
      scope:"signed-system-child-only"}'
