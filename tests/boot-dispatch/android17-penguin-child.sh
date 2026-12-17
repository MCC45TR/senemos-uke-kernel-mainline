#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC regression. Never send a request to the release signer.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 ]] || { echo "Usage: ${0##*/} PRODUCT_OUT FSTAB INIT_SHA256" >&2;exit 2; }
product=$(realpath -e "$1")
fstab=$(realpath -e "$2")
here=$(cd "$(dirname "$0")/../../boot/android17/penguin" && pwd)
[[ $(stat -f -c %T /dev/shm) == tmpfs ]]
tmp=$(mktemp -d)
keys=$(mktemp -d /dev/shm/uke-child.XXXXXXXX)
trap 'find "$keys" "$tmp" -depth -delete' EXIT
cd "$tmp"
(( $(df --output=avail -B1 . |tail -1) > 12000000000 ))
digest() { sha256sum <"$1" |cut -d' ' -f1; }
receipt=$(digest "$product/framework.sha256")
cat >"$keys/sign-test" <<'EOF'
#!/usr/bin/env bash
set -eu
dir=$(dirname "$0")
[[ $1 == "SHA256_RSA$(cat "$dir/bits")" ]]
cmp "$dir/public.pem" "$2"
touch "$dir/called"
if [[ -e $dir/invalid ]]; then
    cat >/dev/null
    exec head -c "$(($(cat "$dir/bits") / 8))" /dev/zero
fi
exec openssl rsautl -sign -raw -inkey "$dir/private.pem"
EOF
chmod 700 "$keys/sign-test"
sign() {
    bash "$here/sign-framework.sh" "$1" "$2" "$keys/public.pem" "$3" "$4" "$keys/sign-test" "$5"
}
reject() {
    if sign "$@" >failure 2>&1;then echo 'Unexpected framework signature' >&2;exit 1;fi
    [[ ! -e $keys/called ]]
}
for bits in 2048 4096;do
    echo "$bits" >"$keys/bits"
    openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:"$bits" -out "$keys/private.pem" 2>key.log
    openssl pkey -in "$keys/private.pem" -pubout -out "$keys/public.pem"
    avbtool extract_public_key --key "$keys/public.pem" --output key.avbpubkey
    key=$(digest key.avbpubkey)
    reject "$product" "$key" "$key" 1 wrong-receipt
    reject "$product" "$receipt" "$receipt" 1 wrong-key
    reject "$product" "$receipt" "$key" 0 rollback
    reject "$product" "$receipt" "$key" 18446744073709551616 overflow
    sign "$product" "$receipt" "$key" 1 "$bits"
    [[ -f $keys/called ]]
    unlink "$keys/called"
    reject "$product" "$receipt" "$key" 1 "$bits"
    (cd "$bits";sha256sum --strict --quiet -c SHA256SUMS)
    child=$bits/vbmeta_system.img
    jq -e --arg pin "$(digest "$child")" --arg key "$key" --arg bits "$bits" '
        .algorithm=="SHA256_RSA"+$bits and .rollback_index=="1" and .chain_location==1 and
        .avbpubkey_sha256==$key and .vbmeta_system_sha256==$pin' "$bits/child.json" >/dev/null
    bash "$here/prepare-prelink-inputs.sh" "$product" "$3" "$fstab" "$child" "$(digest "$child")" "inputs-$bits"
    cmp "$child" "inputs-$bits/vbmeta_system.img"
    echo "PASS external RSA $bits test helper and matching PenguinOS prelink"
done
touch "$keys/invalid"
if sign "$product" "$receipt" "$key" 1 invalid >failure 2>&1;then
    echo 'Unexpected acceptance of an invalid signature' >&2
    exit 1
fi
[[ -f $keys/called && ! -e invalid ]]
unlink "$keys/called"
unlink "$keys/invalid"
echo 'PASS invalid helper signature refused without publishing'
mkdir modified
cp --reflink=auto "$product"/{system,system_ext,product}.img "$product/framework.sha256" modified/
byte=$(od -An -tu1 -j4096 -N1 modified/product.img)
printf '%b' "\\$(printf '%03o' "$((byte ^ 1))")" |dd of=modified/product.img bs=1 seek=4096 conv=notrunc status=none
reject modified "$receipt" "$key" 1 changed
grep -Fxq 'PenguinOS child refused at images' failure
(cd modified;sha256sum system.img system_ext.img product.img >framework.sha256)
reject modified "$(digest modified/framework.sha256)" "$key" 1 changed-tree
grep -Fxq 'PenguinOS child refused at hashtree' failure
echo 'PASS wrong receipt, key, index, overwrite, image and hash-tree refusal before signing'
cp --reflink=auto --sparse=always "$product/product.img" modified/product.img
offset=$(avbtool info_image --image modified/product.img |awk '/FEC offset:/ {print $3}')
[[ $offset =~ ^[1-9][0-9]*$ ]]
byte=$(od -An -tu1 -j"$offset" -N1 modified/product.img)
printf '%b' "\\$(printf '%03o' "$((byte ^ 1))")" |
    dd of=modified/product.img bs=1 seek="$offset" conv=notrunc status=none
(cd modified;sha256sum system.img system_ext.img product.img >framework.sha256)
reject modified "$(digest modified/framework.sha256)" "$key" 1 changed-fec
grep -Fxq 'FEC mismatch in product.img' failure
echo 'PASS modified parity rejected before signing'
