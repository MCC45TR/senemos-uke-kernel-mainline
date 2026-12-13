#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare a boot observation against independently approved signed images.
# This does not establish trust in the supplied images or bootloader.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 8 ]]; then
    echo "Usage: ${0##*/} AVBTOOL IMAGE_DIR ROOT_SHA256 CHILD_SHA256 ROOT_AVBPUBKEY_SHA256 CHILD_AVBPUBKEY_SHA256 _a|_b FILTERED_FIELDS" >&2
    exit 2
fi
fail() { printf 'AxionOS AVB handoff rejected at %s\n' "$1" >&2; exit 1; }
for h in "$3" "$4" "$5" "$6"; do [[ $h =~ ^[0-9a-f]{64}$ && ! $h =~ ^0+$ ]] || fail pin; done
[[ $7 == _a || $7 == _b ]] || fail slot
source "$(dirname -- "$0")/axion-avb-signatures.sh"
avb=$(realpath -e -- "$1")
dir=$(realpath -e -- "$2")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
[[ -f $8 && ! -L $8 ]] || fail fields
head -c 1025 -- "$8" > "$tmp/observed"
cd "$tmp"
work=$PWD
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
word() { od -An -v --endian=big -tu"$2" -j"$3" -N"$2" -- "$1" | xargs; }
snapshot() {
    local file=$1 pin=$2 cap=$3 index=$4 aux end
    [[ -f $dir/$file && ! -L $dir/$file ]] || fail input
    head -c "$((cap+1))" -- "$dir/$file" > "$file"
    [[ $(stat -c %s "$file") == "$cap" && $(digest "$file") == "$pin" ]] || fail identity
    [[ $(head -c4 "$file") == AVB0 && $(word "$file" 4 120) == 0 ]] || fail flags
    [[ $(word "$file" 4 28) == 2 && $(word "$file" 8 12) == 576 &&
       $(word "$file" 8 112) == "$index" && $(word "$file" 4 124) == 0 ]] || fail profile
    aux=$(word "$file" 8 20)
    [[ $aux =~ ^[0-9]{1,4}$ ]] || fail layout
    end=$((832+aux))
    ((aux%64 == 0 && end <= cap)) || fail layout
    (trap 'fail signature' ERR; verify_avb_rsa "$file" 4096 key) > "$file.verification"
    [[ $(digest key) == "$5" ]] || fail key
    head -c "$end" "$file" >> structures
    "$avb" info_image --image "$file" > "$file.info"
}
snapshot vbmeta.img "$3" 8192 0 "$5"
snapshot vbmeta_system.img "$4" 4096 1 "$6"
# Only this specific, single-child chain is supported.
(trap 'fail chain' ERR; extract_system_chain_key vbmeta.img 4096 chain-key) > location
[[ $(<location) == 1 && $(digest chain-key) == "$6" ]] || fail chain
if grep -q '^    Chain Partition descriptor:' vbmeta_system.img.info; then fail chain; fi
hash=$(digest structures)
size=$(stat -c %s structures)
[[ $("$avb" calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256) == "$hash" ]] || fail digest
# The public-key digest was introduced after the original AVB fields.
printf 'androidboot.%s\n' "slot_suffix=$7" verifiedbootstate=orange vbmeta.device_state=unlocked \
    veritymode=enforcing vbmeta.hash_alg=sha256 "vbmeta.size=$size" "vbmeta.digest=$hash" > expected
if grep -q '^androidboot[.]vbmeta[.]public_key_digest=' observed; then
    printf 'androidboot.vbmeta.public_key_digest=%s\n' "$5" >> expected
fi
cmp -s expected observed || fail observation
jq -n --arg slot "$7" --arg root "$3" --arg child "$4" --arg key "$5" --arg child_key "$6" --arg digest "$hash" \
    --argjson size "$size" --arg fields "$(digest observed)" \
    '{scope:"vbmeta-handoff-comparison-only",profile_id:"axionos-2.9-20261208-gms-uke",
      slot_suffix:$slot,vbmeta_sha256:$root,vbmeta_system_sha256:$child,root_avbpubkey_sha256:$key,child_avbpubkey_sha256:$child_key,
      observed_fields_sha256:$fields,vbmeta_size:$size,vbmeta_digest:$digest}'
