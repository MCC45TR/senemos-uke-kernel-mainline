#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Convert the fully composed 7.3.8 shared recipe, leaving its package
# revision, kernel patches, recovery and every other input with the owner.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
umask 077
[[ $# == 7 ]] || {
    echo "Usage: $0 CUMULATIVE_SPEC GMS_STOCK SIGNED_CHILD CHILD_SHA256 AVBPUBKEY_SHA256 SYSTEM_VERITY_ROOT NEW_DIR" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
[[ -f $1 && ! -L $1 && ! -e $7 && ! -L $7 ]]
bash "$here/check-axion-sequence.sh" "$1"
output=$(realpath -m -- "$7")
work=$(mktemp -d -- "$output.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
# The first-stage generator and module verifier must agree on the profile.
# Check the already composed source, never roll back a newer producer layer.
layers=$here/../../../kernel/patches
name=uke-axion-memory-738
(cd "$layers/$name"; sha256sum --check --strict --quiet SHA256SUMS)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$layers" -cJf "$work/layer.tar.xz" "$name"
layer=$(sha256sum < "$work/layer.tar.xz" | cut -d ' ' -f1)
if [[ $(grep -Fc ' "%{SOURCE647}" | sha256sum -c --strict' "$1") != 1 ]] ||
   ! grep -Fxq "echo $layer \"%{SOURCE647}\" | sha256sum -c --strict" "$1"; then
    echo "Cumulative Source647 differs from the local Android first-stage producer" >&2
    exit 1
fi
bash "$here/prepare-axion-inputs.sh" "$2" "$3" "$4" "$5" "$6" "$work/inputs"
result=$work/result
mkdir -p "$result"/{SPECS,SOURCES}
tar --sort=name --format=gnu --mtime=@1797033600 --numeric-owner --owner=0 --group=0 \
    --mode=0644 -C "$here/axion-gms" -cJf "$result/SOURCES/uke-axion-gms-build.tar.xz" \
    stage.sh first-stage-header.sh boot-receipt.sh finish.sh
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
tools=$(digest "$result/SOURCES/uke-axion-gms-build.tar.xz")
archive=uke-shared-axion-20261208-gms-inputs.tar.xz
mv -- "$work/inputs/$archive" "$result/SOURCES/"
input=$(digest "$result/SOURCES/$archive")
ref=$(jq -er --arg child "$4" --arg sha "$input" '
    select(.profile=="axionos-2.9-20261208-gms-uke" and .source644_sha256==$sha and
           .vbmeta_system_sha256==$child) | .reference_vbmeta_system_sha256' "$work/inputs/inputs.json")
spec=$result/SPECS/senemos-uke-linux-kernel-mainline-unstable.spec
awk -v tools="$tools" -v input="$input" -v archive="$archive" -v child="$4" -v reference="$ref" '
    /^Source529: uke-unified-axion-inputs.tar.xz$/ {
        print "Source529: uke-axion-gms-build.tar.xz"; s529++; next
    }
    /^Source644: uke-shared-axion-inputs.tar.xz$/ {
        print "Source644: " archive; s644++; next
    }
    /^echo 7cb3ec3dc6a45e29079bad888eb35cb3eed039a8d40f39170b73d3919611d0f2 %\{SOURCE528\}/ {proof++}
    /^echo 5605fcd8b4571ade5c9408a1639418adfea809dfc9699cb1386d3909cb2a31de %\{SOURCE643\}/ {shared++}
    /^export UKE_UNIFIED_AXION_INPUT_DIR=\$PWD\/native-generated\/uke-unified-axion-inputs$/ {
        print "gms_builder=$PWD/native-generated/uke-axion-gms-build"
        print "echo " tools " %{SOURCE529} | sha256sum -c --strict --quiet"
        print "mkdir \"$gms_builder\""
        print "tar -xJf %{SOURCE529} -C \"$gms_builder\""
        if (getline!=1 || $0!="echo bb32b0c488f1b3e08d8898d24beefb8466ca58db72006cf7621b631c0bb25bbe %{SOURCE529} | sha256sum -c --strict --quiet") exit 1
        if (getline!=1 || $0!="mkdir -p \"$UKE_UNIFIED_AXION_INPUT_DIR\"") exit 1
        if (getline!=1 || $0!="tar -xJf %{SOURCE529} -C \"$UKE_UNIFIED_AXION_INPUT_DIR\"") exit 1
        prep++; next
    }
    /^echo 4d4692caac564052e3c26d5572288cb406502f1e678ead5461e0e2b7271ca2fc %\{SOURCE644\}/ {
        print "echo " input " %{SOURCE644} | sha256sum -c --strict --quiet"; pin++; next
    }
    $0=="bash \"$axion_layer/stage.sh\" \"$unified_proof_assets\" \"$shared_senemos_producer\"" {
        print
        print "bash \"$gms_builder/boot-receipt.sh\" --check-producer boot-recipe/src/boot/build-payload.sh"
        print "bash \"$gms_builder/stage.sh\" \"$unified_proof_assets\" \"$shared_senemos_producer\""
        stage++; next
    }
    /UKE_SHARED_ANDROID_VBMETA_SHA256=c6087a6faf9485577cca422b86317117bb7c51783149c0dbe936e5fab20287a0 / {
        if (!/with-unified-boot-proof.sh/ || !/UKE_SHARED_ANDROID_BUILD_INPUT=/) exit 1
        sub(/UKE_SHARED_ANDROID_VBMETA_SHA256=[a-f0-9]+ /,
            "UKE_SHARED_ANDROID_REFERENCE_VBMETA_SHA256=" reference " UKE_SHARED_ANDROID_VBMETA_SHA256=" child " ")
        print
        print "bash \"$gms_builder/finish.sh\" \"$shared_senemos_producer\" \"%{_uke_out}\" \"%{krel}\" " child " " reference
        build++; next
    }
    $0=="proof=%{_uke_out}/unified-boot-proof" {
        print "proof=%{_uke_out}/shared-android-build/final"; bound++; next
    }
    /^jq -e --arg profile axionos-2.9-20261123-uke / {
        sub(/axionos-2.9-20261123-uke/,"axionos-2.9-20261208-gms-uke"); profile++
    }
    /[.]proof_source_commit/ && / = 592aaf4e0e5663bb26f577c06272f5a13d26d1f4$/ {
        sub(/592aaf4e0e5663bb26f577c06272f5a13d26d1f4$/,"f2cde1f158d431343243f58ab30f36e652771dca"); commit++
    }
    /install -m0644 "\$shared_request"\// {
        print; print "install -m0755 \"$shared_request/axion-boot-modules\" \"$shared_destination/\""
        helper++; next
    }
    /^install -m0644 "\$proof"\/\{senemos-uke-unified.boot.img,/ {
        print "for asset in senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 SHA256SUMS axion-boot-modules; do"
        print "    ln \"$shared_destination/$asset\" \"$unified/$asset\""
        print "done"
        if (getline!=1 || !/axionos-2.9-20261123-uke; then install -m0755 "\$proof\/axion-boot-modules"/) exit 1
        alias_count++; next
    }
    {print}
    END {
        if (s529!=1 || s644!=1 || proof!=1 || shared!=1 || prep!=1 || pin!=1 || stage!=1 ||
            build!=1 || bound!=1 || profile!=1 || commit!=1 || helper!=1 || alias_count!=1) exit 1
    }
' "$1" > "$spec"
if grep -Eq 'UKE_UNIFIED_AXION_INPUT_DIR|axionos-2.9-20261123-uke|uke-unified-axion-inputs[.]tar|c6087a6faf948557' "$spec"; then exit 1; fi
jq --arg parent "$(digest "$1")" --arg rendered "$(digest "$spec")" --arg tools "$tools" --arg layer "$layer" \
    '. + {parent_spec_sha256:$parent,rendered_spec_sha256:$rendered,source529_sha256:$tools,source647_sha256:$layer}' \
    "$work/inputs/inputs.json" > "$result/inputs.json"
mv -T --no-clobber "$result" "$output"
[[ ! -e $result ]]
