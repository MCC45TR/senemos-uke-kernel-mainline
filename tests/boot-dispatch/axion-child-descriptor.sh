#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Isolated AVB interoperability checks. The filesystem control has the stock
# init, so it must not pass the production signing gate.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 4 ]]; then
    echo "Usage: ${0##*/} AVBTOOL STOCK_CHILD OFFLINE_SYSTEM_CONTROL VERITY_ROOT" >&2
    exit 64
fi
tool=$(realpath -e -- "$1")
stock=$(realpath -e -- "$2")
system=$(realpath -e -- "$3")
root=$4
here=$(realpath -e -- "$(dirname -- "$0")/../../boot/image")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
bash "$here/prepare-axion-child-descriptor.sh" "$tool" "$stock" "$system" "$root" system.vbmeta
if bash "$here/prepare-axion-child-descriptor.sh" "$tool" "$stock" "$system" "$(digest "$stock")" wrong >log 2>&1; then exit 1; fi
[[ ! -e wrong ]]
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out private.pem 2>key.log
openssl pkey -in private.pem -pubout -out public.pem
"$tool" extract_public_key --key public.pem --output public.avbpubkey
key=$(digest public.avbpubkey)
cat > sign-control <<'HELPER'
#!/usr/bin/env bash
set -eu
[[ $1 == SHA256_RSA4096 ]]
dir=$(dirname -- "$0")
cmp "$dir/public.pem" "$2"
touch "$dir/called"
exec openssl rsautl -sign -raw -inkey "$dir/private.pem"
HELPER
chmod 0700 sign-control
"$tool" make_vbmeta_image --output control.img --algorithm SHA256_RSA4096 \
    --key "$tmp/public.pem" --signing_helper "$tmp/sign-control" --flags 0 --padding_size 4096 \
    --rollback_index 1 --rollback_index_location 0 \
    --include_descriptors_from_image "$stock" --include_descriptors_from_image system.vbmeta
[[ -e called ]]
bash "$here/verify-axion-system-child.sh" "$stock" control.img "$(digest control.img)" "$key" "$root" > checked
jq -e --arg root "$root" '.system_verity_root==$root' checked >/dev/null
unlink called
mkdir control
cp --reflink=auto -- "$system" control/system.img
jq -n --arg sha "$(digest control/system.img)" --arg root "$root" --arg ref "$(digest "$stock")" '
    {schema_version:1,stage:"prelink",profile_id:"axionos-2.9-20261208-gms-uke",
     fastboot_sha256:"2a521ffc838593889fc4eaa46e4e8a13a17d99402d60461dd308b06006cc116a",
     reference_vbmeta_system_sha256:$ref,images:{"system.img":{sha256:$sha,verity_root_digest:$root}},
     init_rpm:null}
' > control/system-prelink.json
if bash "$here/sign-axion-system-child.sh" "$tool" "$stock" control "$(digest control/system-prelink.json)" \
    public.pem "$key" ./sign-control refused 2>error; then exit 1; fi
[[ ! -e called && ! -e refused && ! -s error ]]
echo 'Verified AVB helper and system descriptor. Refused wrong root and absent signed init receipt before signing.'
