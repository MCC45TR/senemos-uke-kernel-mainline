#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline RPM recipe and real first-stage checks. Never submit this fixture.
set -Eeuo pipefail
export LC_ALL=C
umask 077
negative=false
if [[ ${1:-} == --reject-older-stage ]]; then negative=true; shift; fi
[[ $# == 5 ]] || { echo "Usage: $0 [--reject-older-stage] AVBTOOL SPEC SOURCES GMS_STOCK GMS_FIRST_STAGE" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(realpath -e -- "$here/../..")
rpm=$repo/packaging/rpm/kernel
tool=$(realpath -e -- "$1")
parent=$(realpath -e -- "$2")
sources=$(realpath -e -- "$3")
gms=$(realpath -e -- "$4")
first=$(realpath -e -- "$5")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
release=$(jq -er .release_id "$first/android-ramdisk.json")
profile=$repo/kernel/patches/boot/uke-axion-memory-738/axion-uke-20261208-gms.json
cp -- "$gms/vbmeta_system.img" ref
root=$(printf 'test fixture' | sha256sum | cut -d ' ' -f1)
printf '%s' "$root" | xxd -r -p | dd of=ref bs=1 seek=1970 conv=notrunc status=none
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out ephemeral.pem 2>key.log
"$tool" extract_public_key --key ephemeral.pem --output test.avbpubkey
"$tool" make_vbmeta_image --output child --algorithm SHA256_RSA4096 --key ephemeral.pem \
    --flags 0 --padding_size 4096 --rollback_index 1 --rollback_index_location 0 \
    --include_descriptors_from_image ref
render() {
    bash "$rpm/use-axion-gms.sh" "$1" "$gms" child "$(digest child)" "$(digest test.avbpubkey)" "$root" "$2"
}
render "$parent" a
render "$parent" b
diff -qr a b
# Exercise a real producer with its isolated checks hoisted before the stable
# overlays, a broken continuation, and a test command which ignores failure.
for fault in early split unchecked; do
    case $fault in
        early) awk '/uke-axion-checks/{next}
             {print} /axion_layer\/stage[.]sh/{print "bash \"$axion_layer/tests.sh\" \"$PWD\""}' "$parent" ;;
        split) sed '/linux-7[.]3[.]8-rebase[.]tsv" \\$/s/\\$//' "$parent" ;;
        unchecked) sed '/uke-axion-checks/s/bash -ec/bash -c/' "$parent" ;;
    esac > bad-order
    if render bad-order rejected 2>error || [[ -e rejected ]]; then exit 1; fi
    grep -Fq 'Axion checks must run inside' error
done
sed '/"%{SOURCE647}" | sha256sum/s/^echo /echo x/' "$parent" > stale
if render stale rejected 2>error || [[ -e rejected ]]; then exit 1; fi
grep -Fq 'Cumulative Source647 differs' error
sed '/^Source529:/d' "$parent" > no-anchor
if render no-anchor rejected || [[ -e rejected ]]; then exit 1; fi
spec=$(realpath a/SPECS/*.spec)
if render "$spec" rejected || [[ -e rejected ]]; then exit 1; fi
rpmspec --target aarch64 --define 'dist .fc46' --define "_topdir $tmp/a" -P "$spec" > expanded
for pair in 'prep build' 'build install' 'install files'; do
    read -r from to <<< "$pair"
    sed -n "/^%$from$/,/^%$to/p" expanded | sed '1d;$d' > "$from.sh"
    [[ -s $from.sh ]]
    bash -n "$from.sh"
done
bash "$rpm/check-axion-sequence.sh" build.sh
jq -e --arg spec "$(digest "$spec")" --arg parent "$(digest "$parent")" \
    --arg s529 "$(digest a/SOURCES/uke-axion-gms-build.tar.xz)" \
    --arg s644 "$(digest a/SOURCES/uke-shared-axion-20261208-gms-inputs.tar.xz)" '
    .rendered_spec_sha256==$spec and .parent_spec_sha256==$parent and
    .source529_sha256==$s529 and .source644_sha256==$s644
' a/inputs.json >/dev/null
grep -Fq "UKE_SHARED_ANDROID_VBMETA_SHA256=$(digest child) " build.sh
grep -Fq 'proof=' install.sh
# shellcheck disable=SC2016 # Match literal variables in the generated RPM script.
grep -Fq 'ln "$shared_destination/$asset" "$unified/$asset"' install.sh
# Exercise the generated install commands with isolated file identities.
# Nothing from this tree is used for a kernel build or a device installation.
mkdir request bundle alias
shared_request=$tmp/request
bundle=$tmp/bundle
unified=$tmp/alias
shared_destination=$bundle/shared-signing-input
for asset in senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 axion-boot-modules; do
    printf '%s\n' "$asset" > "$shared_request/$asset"
done
cp "$shared_request/senemos-uke-unified.boot.img" "$bundle/linux.img"
(cd request; sha256sum senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 \
    axion-boot-modules > SHA256SUMS)
# shellcheck disable=SC2016 # These variables belong to the producer.
sed -n '/^(cd "\$shared_request" /,/^(cd "\$shared_destination" /p
        /^for asset in senemos-uke-unified.boot.img /,/^(cd "\$unified" /p' install.sh > links
[[ $(wc -l <links) == 11 ]]
# Never execute an unreviewed snippet from the supplied spec.
[[ $(digest links) == f94145aed8193beada13e6f6fb9ef8d5ba98d8bbfcb17e7467ab47c23832dfc0 ]]
# shellcheck disable=SC1091
source ./links
for asset in senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 SHA256SUMS axion-boot-modules; do
    [[ $shared_destination/$asset -ef $unified/$asset ]]
done
[[ $bundle/linux.img -ef $unified/senemos-uke-unified.boot.img && -x $unified/axion-boot-modules ]]
mkdir tools shared proof
tar xf a/SOURCES/uke-axion-gms-build.tar.xz -C tools
# shellcheck disable=SC2016 # These variables belong to the producer.
grep -Fxq 'bash "$gms_builder/boot-receipt.sh" --check-producer boot-recipe/src/boot/build-payload.sh' build.sh
cmp tools/boot-receipt.sh "$rpm/axion-gms/boot-receipt.sh"
# shellcheck disable=SC2016 # These variables belong to the producer.
grep -Fxq 'bash "$here/boot-receipt.sh" --verify "$android/senemos-boot.json" "$json"' tools/finish.sh
for asset in uke-shared-senemos-producer uke-unified-boot-proof uke-axion-memory-738; do
    pin=$(digest "$sources/$asset.tar.xz")
    grep -Fq "echo $pin " "$spec"
done
tar xf "$sources/uke-shared-senemos-producer.tar.xz" -C shared
tar xf "$sources/uke-unified-boot-proof.tar.xz" -C proof
tar xf "$sources/uke-axion-memory-738.tar.xz"
android=boot/initramfs/android
client="$android/axion-boot-modules.cpp"
cp "shared/$client" pristine
cp "proof/$client" proof-pristine
printf '\n' >> "shared/$client"
if bash uke-axion-memory-738/stage-memory-client.sh proof shared >mismatch 2>&1; then exit 1; fi
grep -Fq 'axion-boot-modules.cpp: FAILED' mismatch
cmp proof-pristine "proof/$client"
[[ ! -e proof/$android/ashmem-client.h ]]
mv pristine "shared/$client"
bash uke-axion-memory-738/stage.sh proof shared
uapi=$(awk '$2=="drivers/staging/android/uapi/ashmem.h" {print $1}' uke-axion-memory-738/ashmem-android.sha256)
for variant in proof shared; do
    cmp "uke-axion-memory-738/ashmem-client.h" "$variant/$android/ashmem-client.h"
    [[ $(digest "$variant/$android/ashmem-uapi.h") == "$uapi" ]]
    grep -Fq -- '--check-shared-memory' "$variant/$client"
    awk '
        /uname\(&kernel\)/ {release=NR}
        /return shared_memory::check\(\);/ {probe=NR}
        /return load_native_hardware_modules\(\);|std::ifstream modules\(/ && !action {action=NR}
        END {exit !(release && release < probe && probe < action)}
    ' "$variant/$client"
done
if bash uke-axion-memory-738/stage-memory-client.sh proof shared >duplicate 2>&1; then exit 1; fi
tar -xOJf "$sources/senemos-uke-boot-recipe.tar.xz" boot-recipe/src/boot/build-payload.sh > producer
bash tools/boot-receipt.sh --check-producer producer
sed 's/,payload_sha256,/,.payload_sha256,/' producer > invalid
if bash tools/boot-receipt.sh --check-producer invalid 2>producer.error; then exit 1; fi
grep -Fq 'syntax error' producer.error
# shellcheck disable=SC2016 # These variables belong to the producer.
sed 's/\.module_inventory_sha256==\$module_inventory/true/' producer > unbound
if bash tools/boot-receipt.sh --check-producer unbound 2>producer.error; then exit 1; fi
grep -Fq 'accepted an inconsistent module_inventory_sha256' producer.error
bash tools/stage.sh proof shared
if grep -Fq 'Source650: uke-shared-proof-order-738.patch' "$spec"; then
    order=$sources/uke-shared-proof-order-738.patch
    hook=proof/packaging/rpm/kernel/with-unified-boot-proof.sh
    grep -Fq "echo $(digest "$order") \"%{SOURCE650}\" " "$spec"
    grep -Fq "echo $(digest "$hook") \"\$proof_hook\" " "$spec"
    git -C proof apply --whitespace=error-all "$order"
    grep -Fq "echo $(digest "$hook") \"\$proof_hook\" " "$spec"
    bash -n "$hook"
fi
hook=proof/boot/image/build-unified-proof.sh
grep -q 'build-fedora-payload.sh' "$hook"
grep -q 'verity_fec_decode' "$hook"
if grep -Eq 'link-unified-image.sh|build-axion-first-stage.sh|compose-unified' "$hook"; then exit 1; fi
if bash tools/stage.sh proof shared >repeat 2>&1; then exit 1; fi
cmp "$profile" shared/boot/initramfs/android/axion-uke-20261208-gms.json
payload=$first/first-stage.cpio.gz
if "$negative"; then
    jq -e '.profile_id=="axionos-2.9-20261208-gms-uke" and (.first_stage_module_names|length)==37' \
        "$first/android-ramdisk.json" >/dev/null
    if bash tools/first-stage-header.sh "$profile" "$first/android-ramdisk.json" "$payload" "$release" >bad 2>&1; then
        exit 1
    fi
    echo 'GMS recipe and install checks passed. Rejected stale producer and older 37-module payload.'
    exit 0
fi
bash tools/first-stage-header.sh "$profile" "$first/android-ramdisk.json" "$payload" "$release" > header
grep -q 'expected_modules{' header
for edit in '.first_stage_module_names|=reverse' 'del(.first_stage_module_names[-1])' \
    '.persist_block_readonly=false' '.fastboot_sha256="wrong"' '.fstab_sha256="wrong"' \
    '.ota_sha256=.fastboot_sha256' '.profile_id="axionos-2.9-20261123-uke"' '.release_id="different"'; do
    jq "$edit" "$first/android-ramdisk.json" > changed
    if bash tools/first-stage-header.sh "$profile" changed "$payload" "$release" >bad 2>&1; then exit 1; fi
done
echo 'GMS recipes reproduced, expanded and staged. Verified module order and eight refusal cases.'
