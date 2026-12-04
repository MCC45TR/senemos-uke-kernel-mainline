#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host input normalization. The archive entries and metadata remain byte-identical.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 5 ]] || {
    echo "Usage: ${0##*/} combined|generic-init-boot INSPECTOR INPUT INPUT_SHA256 NEW_OUTPUT_DIRECTORY" >&2
    exit 2
}

role=$1
inspector=$(realpath -e -- "$2")
input=$(realpath -e -- "$3")
sha=$4
output=$(realpath -m -- "$5")
[[ $role == combined || $role == generic-init-boot ]]
[[ -x $inspector && -f $input && $sha =~ ^[0-9a-f]{64}$ ]]
[[ ! -e $output && ! -L $output ]]
bytes=$(stat -c %s "$input")
((bytes > 0 && bytes <= 64 * 1024 * 1024))
printf '%s  %s\n' "$sha" "$input" | sha256sum -c --strict --quiet

work=$(mktemp -d "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
compressed=$input
if [[ $role == generic-init-boot ]]; then
    ((bytes >= 4096 && bytes <= 8388608))
    [[ $(head -c 8 -- "$input") == 'ANDROID!' ]]
    read -r kernel_size ramdisk_size _ header_size < <(od -An -t u4 --endian=little -j8 -N16 "$input")
    read -r header_version < <(od -An -t u4 --endian=little -j40 -N4 "$input")
    ((kernel_size == 0 && header_version == 4 && header_size == 1584))
    ((ramdisk_size > 0 && ramdisk_size <= bytes - 4096))
    compressed=$work/ramdisk
    dd if="$input" of="$compressed" iflag=skip_bytes,count_bytes skip=4096 count="$ramdisk_size" status=none
fi

magic=$(od -An -v -tx1 -N6 "$compressed" | tr -d ' \n')
case $magic in
    1f8b08*) decode=(gzip -dc --); codec=gzip ;;
    02214c18*|04224d18*) decode=(lz4 -dc --); codec=lz4 ;;
    303730373031) decode=(cat --); codec=newc ;;
    *) echo 'Unsupported Android ramdisk compression' >&2; exit 1 ;;
esac
"${decode[@]}" "$compressed" | head -c 134217729 > "$work/archive"
archive_bytes=$(stat -c %s "$work/archive")
((archive_bytes > 0 && archive_bytes <= 134217728))
mkdir "$work/result"
payload=$work/result/first-stage.cpio.gz
gzip -n -9 < "$work/archive" > "$payload"
payload_bytes=$(stat -c %s "$payload")
hash=$(sha256sum < "$payload")
hash=${hash%% *}
"$inspector" --inspect-android "$payload" "$payload_bytes" "$archive_bytes" "$hash"

# Android's generic first-stage init is static. A combined Uke operand also
# carries the fstab selected by the fitted androidboot.hardware value.
cpio -i --quiet --to-stdout init < "$work/archive" > "$work/init"
headers=$(readelf -lW "$work/init")
dynamic=$(readelf -dW "$work/init")
[[ $headers == *LOAD* && $headers != *INTERP* && $dynamic != *NEEDED* ]]
if [[ $role == combined ]]; then
    cpio -i --quiet --to-stdout first_stage_ramdisk/fstab.qcom < "$work/archive" > "$work/fstab"
    awk '
        $1 ~ /^#/ || NF == 0 {next}
        $2 ~ /^\/(system|vendor|product)$/ {
            if (NF != 5 || $1 != substr($2, 2) || $3 !~ /^(erofs|ext4)$/ || seen[$2,$3]++ ||
                $5 !~ /(^|,)logical(,|$)/ || $5 !~ /(^|,)first_stage_mount(,|$)/ ||
                $5 !~ /(^|,)slotselect(,|$)/) exit 1
            avb = keys = ""
            count = split($5, options, ",")
            for (i = 1; i <= count; i++) {
                if (options[i] ~ /^avb($|=)/) {
                    if (avb || options[i] !~ /^avb(=[A-Za-z0-9_]+)?$/) exit 1
                    avb = options[i]
                }
                if (options[i] ~ /^avb_keys=/) {
                    if (keys || options[i] == "avb_keys=") exit 1
                    keys = options[i]
                }
            }
            if (!avb || ($2 in chain && (chain[$2] != avb || chain_keys[$2] != keys))) exit 1
            chain[$2] = avb
            chain_keys[$2] = keys
        }
        END {if (!chain["/system"] || !chain["/vendor"] || !chain["/product"]) exit 1}
    ' "$work/fstab"
fi

jq -n --arg role "$role" --arg codec "$codec" --arg input_sha256 "$sha" --arg payload_sha256 "$hash" \
    --argjson compressed_bytes "$payload_bytes" --argjson archive_bytes "$archive_bytes" '
        {schema_version:1, role:$role, input_compression:$codec, architecture:"aarch64",
          input_sha256:$input_sha256, payload_sha256:$payload_sha256,
          compressed_bytes:$compressed_bytes, archive_bytes:$archive_bytes}
    ' > "$work/result/android-ramdisk.json"
mv -T --no-clobber "$work/result" "$output"
test ! -e "$work/result"
