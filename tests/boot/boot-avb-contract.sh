#!/usr/bin/env bash
# COPR-only native binaries; upstream avbtool is an independent host verifier.
set -Eeuo pipefail
[[ ($# == 4 || $# == 5) && ! -e /etc/senemos/kernel-update.conf ]]
codec=$(realpath "$1") sealer=$(realpath "$2") avbtool=$(realpath "$3") metadata=$(realpath "$4")
validator=''
[[ $# != 5 ]] || validator=$(realpath "$5")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cd "$work"
if [[ -n $validator ]]; then
    python3 "$avbtool" make_vbmeta_image --flags 3 --prop com.android.build.boot.os_version:17 --prop com.android.build.boot.security_patch:2026-01-01 --output A.vbmeta
    python3 "$avbtool" make_vbmeta_image --flags 3 --output B.vbmeta
    openssl genrsa -out fixture.pem 2048 >/dev/null 2>&1
    python3 "$avbtool" extract_public_key --key fixture.pem --output fixture.avb
    python3 "$avbtool" make_vbmeta_image --flags 0 --chain_partition boot:3:fixture.avb --output C.vbmeta
    python3 "$avbtool" make_vbmeta_image --flags 3 --prop com.android.build.boot.os_version:0 --prop com.android.build.boot.security_patch:2026-01-01 --output invalid-os.vbmeta
    python3 "$avbtool" make_vbmeta_image --flags 3 --prop com.android.build.boot.os_version:17 --prop com.android.build.boot.security_patch:2026-13-01 --output invalid-patch.vbmeta
    python3 "$avbtool" make_vbmeta_image --flags 3 --prop com.android.build.boot.os_version:17 --prop com.android.build.boot.os_version:17 --prop com.android.build.boot.security_patch:2026-01-01 --output duplicate.vbmeta
fi
truncate -s 64 Image
printf '\100\000\000\000\000\000\000\000' | dd of=Image bs=1 seek=16 conv=notrunc status=none
printf '\101\122\115\144' | dd of=Image bs=1 seek=56 conv=notrunc status=none
for root in linux userdata; do
    "$codec" create Image "$root.raw" "$root"
    "$sealer" seal "$root.raw" "$root.img" "$metadata"
    "$codec" inspect "$root.img" | jq -e '.os_version_encoded==0 and .avb_footer_present and .image_bytes==100663296 and .ramdisk_bytes==0 and .signature_bytes==0' >/dev/null
    "$codec" check-root "$root.img" "$root" 2>/dev/null || {
        [[ $(dd if="$root.img" bs=1 skip=44 count=1536 status=none | tr -d '\000') == "senemos.root=$root" ]]
    }
    "$codec" extract "$root.img" "$root.Image"
    cmp Image "$root.Image"
    # The complete Android header and raw kernel survive unchanged.
    cmp -n 8192 "$root.raw" "$root.img"
    cp "$root.img" boot.img
    python3 "$avbtool" verify_image --image boot.img > "$root.verify"
    python3 "$avbtool" info_image --image boot.img > "$root.info"
    grep -Fx 'Algorithm:                NONE' "$root.info"
    grep -Fx 'Rollback Index:           1788220800' "$root.info"
    grep -F "com.android.build.boot.os_version -> '14'" "$root.info"
    grep -F "com.android.build.boot.security_patch -> '2026-09-01'" "$root.info"
    grep -F 'Image Size:            8192 bytes' "$root.info"
    [[ $(grep -c 'com.android.build.boot.security_patch' "$root.info") == 1 ]]
    "$sealer" formats "$root.raw" "$metadata" > "$root.formats.json"
    "$sealer" seal "$root.raw" "$root.compat.img" "$metadata" compat
    [[ $(sha256sum "$root.img" | cut -d ' ' -f1) == "$(jq -er .canonical_sha256 "$root.formats.json")" ]]
    [[ $(sha256sum "$root.compat.img" | cut -d ' ' -f1) == "$(jq -er .compatibility.sha256 "$root.formats.json")" ]]
    "$codec" inspect "$root.compat.img" | jq -e '.os_version_encoded==570425768 and .avb_footer_present' >/dev/null
    "$codec" extract "$root.compat.img" "$root.compat.Image"
    cmp Image "$root.compat.Image"
    cp "$root.compat.img" boot.img
    python3 "$avbtool" verify_image --image boot.img > "$root.compat.verify"
    cp "$root.img" patched.img
    [[ $(jq '.compatibility.patches|length' "$root.formats.json") == 2 ]]
    while IFS=$'\t' read -r offset before after; do
        bytes=$((${#before}/2))
        [[ $(dd if=patched.img iflag=skip_bytes,count_bytes skip="$offset" count="$bytes" status=none | od -An -v -tx1 | tr -d ' \n') == "$before" ]]
        printf '%s' "$after" | tr a-f A-F | basenc --base16 -d | dd of=patched.img bs=1 seek="$offset" conv=notrunc status=none
    done < <(jq -r '.compatibility.patches[]|[.offset,.before,.after]|@tsv' "$root.formats.json")
    cmp patched.img "$root.compat.img"
    [[ -z $validator ]] || "$validator" "$root.raw" "$root.img" "$root.compat.img" "$metadata" "$PWD"
    # Independent AOSP code must reject payload mutation.
    printf X | dd of=boot.img bs=1 seek=4160 conv=notrunc status=none
    if python3 "$avbtool" verify_image --image boot.img > mutated.log 2>&1; then
        echo 'AVB verifier accepted mutated payload' >&2; exit 1
    fi
    rm boot.img
done
reject() {
    rm -f refused.img
    if "$sealer" seal "$1" refused.img "$2" > rejected.log 2>&1; then
        echo 'Malformed input accepted' >&2; exit 1
    fi
    [[ ! -e refused.img ]]
}
reject userdata.img "$metadata"
cp "$metadata" bad-meta
printf 'os_version=14\n' >> bad-meta
reject userdata.raw bad-meta
for expression in 's/^os_version=.*/os_version=0/' 's/^os_version=.*/os_version=15/' \
    's/^security_patch=.*/security_patch=2026-02-30/' 's/^security_patch=.*/security_patch=2026-01-01/' \
    's/^rollback_index=.*/rollback_index=-1/' 's/^rollback_index=.*/rollback_index=1788220801/' \
    's/^compat_header_os_version=.*/compat_header_os_version=0/' \
    's/^profile=.*/profile=other/' 's/^stock_boot_sha256=.*/stock_boot_sha256=unknown/' \
    's/^fingerprint=.*/fingerprint=foreign/'; do
    sed "$expression" "$metadata" > bad-meta
    reject userdata.raw bad-meta
done
for offset in 16 24 1584 56; do
    cp userdata.raw bad-image
    printf X | dd of=bad-image bs=1 seek="$offset" conv=notrunc status=none
    if [[ $offset == 56 ]]; then
        # Command-line bytes may be opaque, so corrupt the actual kernel magic.
        printf X | dd of=bad-image bs=1 seek=4152 conv=notrunc status=none
    fi
    reject bad-image "$metadata"
done
ln -s userdata.raw link-image
reject link-image "$metadata"
ln userdata.raw hard-image
reject hard-image "$metadata"
rm hard-image
mkfifo fifo
reject fifo "$metadata"
reject /dev/null "$metadata"
"$sealer" seal userdata.raw new.img "$metadata"
sum=$(sha256sum new.img)
if "$sealer" seal userdata.raw new.img "$metadata" > rejected.log 2>&1; then exit 1; fi
[[ $(sha256sum new.img) == "$sum" ]]
echo 'Native AVB metadata: AOSP verification, exact properties/rollback, roots and kernel bytes, mutation/refusal cases passed'
