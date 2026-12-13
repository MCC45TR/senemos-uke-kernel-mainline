#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose a verified fragment for the Senemos systemd initramfs.
set -Eeuo pipefail
export LC_ALL=C
umask 077
prelink=false
if [[ ${1:-} == --prelink ]]; then
    prelink=true
    shift
fi
[[ ($prelink == true && $# == 7) || ($prelink == false && $# == 8) ]] || {
    printf 'Usage: %s ARM64_ADAPTER HOST_INSPECTOR ANDROID_DIR COHORT COHORT_SHA256 VBMETA_SYSTEM RELEASE NEW_FRAGMENT\n' "${0##*/}" >&2
    printf '       %s --prelink ARM64_ADAPTER HOST_INSPECTOR ANDROID_DIR VBMETA_SYSTEM VBMETA_SYSTEM_SHA256 RELEASE NEW_FRAGMENT\n' "${0##*/}" >&2
    exit 2
}

adapter=$1 inspector=$2 android=$3
shift 3
if [[ $prelink == true ]]; then
    vbmeta=$1 pin=$2 release=$3 fragment=$4
else
    cohort=$1 pin=$2 vbmeta=$3 release=$4 fragment=$5
    [[ -f $cohort && ! -L $cohort ]]
fi
receipt=$android/android-ramdisk.json
payload=$android/first-stage.cpio.gz
[[ $release =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ && $pin =~ ^[a-f0-9]{64}$ ]]
[[ -x $adapter && -x $inspector && ! -e $fragment && ! -L $fragment ]]
for file in "$adapter" "$receipt" "$payload" "$vbmeta"; do [[ -f $file && ! -L $file ]]; done
readelf -hW "$adapter" | grep -Eq 'Machine:.*AArch64'
headers=$(readelf -lW "$adapter")
dynamic=$(readelf -dW "$adapter")
[[ $headers != *INTERP* && $dynamic != *NEEDED* ]]

sha=$(sha256sum < "$payload" | cut -d ' ' -f 1)
vbmeta_sha=$(sha256sum < "$vbmeta" | cut -d ' ' -f 1)
compressed=$(stat -Lc %s "$payload")
vbmeta_bytes=$(stat -Lc %s "$vbmeta")
if [[ $prelink == true ]]; then
    [[ $vbmeta_sha == "$pin" ]] || { echo 'Android child AVB input differs from its independent pin.' >&2; exit 1; }
else
    [[ $(sha256sum < "$cohort" | cut -d ' ' -f 1) == "$pin" ]]
    jq -e --arg release "$release" --arg sha "$sha" --arg vbmeta_sha "$vbmeta_sha" '
        .schema_version==1 and .evidence_class=="source-built" and .release_id==$release and
        .android_payload_sha256==$sha and .images["vbmeta_system.img"]==$vbmeta_sha
    ' "$cohort" >/dev/null
fi
expanded=$(jq -er --arg release "$release" --arg sha "$sha" --argjson compressed "$compressed" '
    select(.schema_version==1 and .role=="combined" and .architecture=="aarch64" and
      .release_id==$release and .payload_sha256==$sha and .compressed_bytes==$compressed and
      .storage_admission=="uke-separate-fedora-v1" and .persist_block_readonly==true and
      .metadata_encryption=="wrappedkey_v0") |
    .archive_bytes | select(type=="number" and .>0 and .<=134217728 and .==floor)
' "$receipt")

out=$(mktemp -d -- "${fragment}.XXXXXXXX")
trap 'find "$out" -depth -delete' EXIT
install -Dm755 "$adapter" "$out/usr/libexec/uke-android-first-stage"
install -Dm400 "$payload" "$out/usr/lib/uke-shared-android/first-stage.cpio.gz"
printf 'uke-android-first-stage 1\n%s\n%s %s %s\n%s %s\n' "$release" "$compressed" "$expanded" "$sha" \
    "$vbmeta_bytes" "$vbmeta_sha" > "$out/usr/lib/uke-shared-android/manifest"
chmod 400 "$out/usr/lib/uke-shared-android/manifest"
"$inspector" --verify-systemd-android "$out/usr/lib/uke-shared-android/manifest" \
    "$out/usr/lib/uke-shared-android/first-stage.cpio.gz" "$vbmeta"
install -d "$out/etc"
printf 'uke-shared-boot-v1\n%s\n' "$release" > "$out/etc/uke-shared-boot.profile"
chmod 644 "$out/etc/uke-shared-boot.profile"
(
    cd "$out"
    sha256sum etc/uke-shared-boot.profile usr/libexec/uke-android-first-stage \
        usr/lib/uke-shared-android/manifest usr/lib/uke-shared-android/first-stage.cpio.gz > SHA256SUMS
)
mv -T --no-clobber -- "$out" "$fragment"
[[ ! -e $out ]]
trap - EXIT
