#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Source under set -Eeuo pipefail with a private work directory.
# Verify the AVB header and auxiliary block using the embedded RSA modulus.
verify_avb_rsa() {
    local image=$1 bits=$2 public_key=$3 size auth aux algorithm hash_offset hash_size
    local signature_offset signature_size key_offset key_size value modulus
    size=$(stat -c %s -- "$image")
    [[ $size -ge 256 && $size -le 8192 && $(head -c 4 -- "$image") == AVB0 ]]
    read -r auth aux < <(od -An -t u8 -j12 -N16 --endian=big -- "$image")
    read -r algorithm < <(od -An -t u4 -j28 -N4 --endian=big -- "$image")
    read -r hash_offset hash_size < <(od -An -t u8 -j32 -N16 --endian=big -- "$image")
    read -r signature_offset signature_size < <(od -An -t u8 -j48 -N16 --endian=big -- "$image")
    read -r key_offset key_size < <(od -An -t u8 -j64 -N16 --endian=big -- "$image")
    for value in "$auth" "$aux" "$hash_offset" "$hash_size" "$signature_offset" "$signature_size" "$key_offset" "$key_size"; do
        [[ $value =~ ^[0-9]{1,4}$ ]]
    done
    case "$bits:$algorithm" in 2048:1|4096:2) ;; *) return 1 ;; esac
    ((256 + auth + aux <= size && hash_size == 32 && hash_offset + hash_size <= auth &&
      signature_size == bits / 8 && signature_offset + signature_size <= auth &&
      key_size == 8 + bits / 4 && key_offset + key_size <= aux))
    dd if="$image" of="$public_key" iflag=skip_bytes,count_bytes skip="$((256 + auth + key_offset))" count="$key_size" status=none
    read -r value < <(od -An -t u4 -N4 --endian=big -- "$public_key")
    [[ $value == "$bits" ]]
    modulus=$(dd if="$public_key" iflag=skip_bytes,count_bytes skip=8 count="$((bits / 8))" status=none |
        od -An -v -tx1 | tr -d '[:space:]')
    [[ $modulus =~ ^[a-f0-9]+$ && ${#modulus} -eq $((bits / 4)) ]]
    printf 'asn1=SEQUENCE:rsa\n[rsa]\nmodulus=INTEGER:0x%s\nexponent=INTEGER:65537\n' "$modulus" > "$work/rsa.cnf"
    openssl asn1parse -noout -genconf "$work/rsa.cnf" -out "$work/rsa.der"
    openssl rsa -RSAPublicKey_in -inform DER -in "$work/rsa.der" -pubout -out "$work/rsa.pem" 2>/dev/null
    {
        head -c 256 -- "$image"
        dd if="$image" iflag=skip_bytes,count_bytes skip="$((256 + auth))" count="$aux" status=none
    } > "$work/authenticated-blocks"
    dd if="$image" of="$work/avb-hash" iflag=skip_bytes,count_bytes skip="$((256 + hash_offset))" count="$hash_size" status=none
    openssl dgst -sha256 -binary "$work/authenticated-blocks" | cmp -- "$work/avb-hash" -
    dd if="$image" of="$work/avb-signature" iflag=skip_bytes,count_bytes skip="$((256 + signature_offset))" count="$signature_size" status=none
    openssl dgst -sha256 -verify "$work/rsa.pem" -signature "$work/avb-signature" "$work/authenticated-blocks"
}

extract_system_chain_key() {
    local image=$1 bits=$2 public_key=$3 auth aux offset length tag bytes location name_bytes key_bytes flags cursor end
    local chain_location=
    read -r auth aux < <(od -An -t u8 -j12 -N16 --endian=big -- "$image")
    read -r offset length < <(od -An -t u8 -j96 -N16 --endian=big -- "$image")
    [[ $offset =~ ^[0-9]{1,4}$ && $length =~ ^[0-9]{1,4}$ ]]
    ((offset + length <= aux && length >= 92))
    cursor=$((256 + auth + offset))
    end=$((cursor + length))
    while ((cursor < end)); do
        ((cursor + 16 <= end))
        read -r tag bytes < <(od -An -t u8 -j "$cursor" -N16 --endian=big -- "$image")
        [[ $tag =~ ^[0-9]{1,4}$ && $bytes =~ ^[0-9]{1,4}$ ]]
        ((bytes % 8 == 0 && cursor + 16 + bytes <= end))
        if [[ $tag == 4 ]]; then
            [[ -z $chain_location ]]
            ((16 + bytes >= 92))
            read -r location name_bytes key_bytes flags < <(od -An -t u4 -j "$((cursor + 16))" -N16 --endian=big -- "$image")
            [[ $location =~ ^[1-9][0-9]?$ && $name_bytes == 13 && $key_bytes == "$((8 + bits / 4))" && $flags == 0 ]]
            ((92 + name_bytes + key_bytes <= 16 + bytes))
            [[ $(dd if="$image" iflag=skip_bytes,count_bytes skip="$((cursor + 92))" count="$name_bytes" status=none) == vbmeta_system ]]
            dd if="$image" of="$public_key" iflag=skip_bytes,count_bytes \
                skip="$((cursor + 92 + name_bytes))" count="$key_bytes" status=none
            chain_location=$location
        fi
        cursor=$((cursor + 16 + bytes))
    done
    [[ -n $chain_location ]]
    printf '%s\n' "$chain_location"
}
