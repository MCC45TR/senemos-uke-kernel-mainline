#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run in the authorized signing environment. Require an independent digest
# of the producer's receipt and a pinned AVB public key. Only the external
# avbtool signing helper has access to the private key.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 8 ]]; then
    echo "Usage: ${0##*/} AVBTOOL STOCK_CHILD PRELINK_DIR RECEIPT_SHA256 PUBLIC_PEM AVBPUBKEY_SHA256 SIGNING_HELPER NEW_DIR" >&2
    exit 64
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
tool=$(realpath -e -- "$1")
source_dir=$(realpath -e -- "$3")
helper=$(realpath -e -- "$7")
output=$(realpath -m -- "$8")
[[ -x $tool && -x $helper && ! -e $output && ! -L $8 ]]
[[ $4 =~ ^[a-f0-9]{64}$ && $6 =~ ^[a-f0-9]{64}$ ]]
for file in "$2" "$source_dir"/{system.img,system-prelink.json} "$5"; do
    [[ -f $file && ! -L $file ]]
done
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
[[ $(stat -c %s "$2") == 4096 && $(stat -c %s "$source_dir/system.img") == 790134784 ]]
[[ $(stat -c %s "$source_dir/system-prelink.json") -le 32768 ]]
work=$(mktemp -d -- "$output.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
openssl pkey -pubin -in "$5" -pubout -out "$work/public.pem"
"$tool" extract_public_key --key "$work/public.pem" --output "$work/key.avbpubkey"
[[ $(digest "$work/key.avbpubkey") == "$6" && $(stat -c %s "$work/key.avbpubkey") == 1032 ]]
cp -- "$2" "$work/reference.img"
cp -- "$source_dir/system-prelink.json" "$work/receipt"
cd "$work"
[[ $(digest receipt) == "$4" ]]
[[ $(digest reference.img) == 599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be ]]
jq -se --arg ref "$(digest reference.img)" '
    def hash: type=="string" and test("^[0-9a-f]{64}$") and (test("^0+$")|not);
    length==1 and (.[0] |
      .schema_version==1 and .stage=="prelink" and .profile_id=="axionos-2.9-20261208-gms-uke" and
      .fastboot_sha256=="2a521ffc838593889fc4eaa46e4e8a13a17d99402d60461dd308b06006cc116a" and
      .reference_vbmeta_system_sha256==$ref and (.images|keys)==["system.img"] and
      (.images["system.img"] | (.sha256|hash) and (.verity_root_digest|hash)) and
      (.init_rpm | .schema_version==1 and .nevra=="uke-axion-init-1.0.0-1.fc46.aarch64" and
        .signing_key_fingerprint=="2204a661ea630a5303500085538797e72a3e4eca" and
        .platform_manifest_sha256=="f76ba83dbc9c235c81c9c75e9d40ebb1707246dca6756889d18c4fb4b46597b0" and
        .init_sha256!="4cad4622a62bc277145c9ec0f770586d00c4c01dd8af5f0fe9c9036a8951ea09" and
        (.rpm_sha256|hash) and (.init_sha256|hash)))
' receipt >/dev/null
cp --reflink=auto -- "$source_dir/system.img" system.img
[[ $(digest system.img) == "$(jq -er '.images["system.img"].sha256' receipt)" ]]
debugfs -R 'dump /system/bin/init init' system.img 2> debugfs.log
[[ $(digest init) == "$(jq -er .init_rpm.init_sha256 receipt)" ]]
if grep -aFq 'oplusboot.verifiedbootstate' init; then exit 1; fi
root=$(jq -er '.images["system.img"].verity_root_digest' receipt)
bash "$here/prepare-axion-child-descriptor.sh" "$tool" reference.img system.img "$root" system.vbmeta
mkdir signed
child=signed/vbmeta_system.signed.img
"$tool" make_vbmeta_image --output "$child" --algorithm SHA256_RSA4096 \
    --key "$work/public.pem" --signing_helper "$helper" --flags 0 --padding_size 4096 \
    --rollback_index 1 --rollback_index_location 0 \
    --include_descriptors_from_image reference.img --include_descriptors_from_image system.vbmeta
bash "$here/verify-axion-system-child.sh" reference.img "$child" "$(digest "$child")" "$6" "$root" > checked
jq --arg prelink "$4" --slurpfile p receipt \
    '. + {system_prelink_sha256:$prelink,init_rpm:$p[0].init_rpm,images:$p[0].images}' checked > signed/child.json
mv -T --no-clobber -- signed "$output"
[[ ! -e signed ]]
