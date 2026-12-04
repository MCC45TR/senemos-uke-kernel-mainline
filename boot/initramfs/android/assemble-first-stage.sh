#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose a verified generic ramdisk with a product fstab and staged modules.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 9 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO INSPECTOR GENERIC_GZIP GENERIC_SHA256 FSTAB FSTAB_SHA256 STAGED_MODULES RELEASE NEW_OUTPUT" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
generator=$(realpath -e -- "$1")
inspector=$(realpath -e -- "$2")
generic=$(realpath -e -- "$3")
generic_hash=$4
fstab=$(realpath -e -- "$5")
fstab_hash=$6
staged=$(realpath -e -- "$7")
release=$8
output=$(realpath -m -- "$9")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ ]]
[[ -x $generator && -x $inspector && -f $generic && -f $fstab && ! -e $output && ! -L $output ]]
[[ $generic_hash =~ ^[0-9a-f]{64}$ && $fstab_hash =~ ^[0-9a-f]{64}$ ]]
compressed_bytes=$(stat -c %s -- "$generic")
fstab_bytes=$(stat -c %s -- "$fstab")
((compressed_bytes > 0 && compressed_bytes <= 67108864 && fstab_bytes > 0 && fstab_bytes <= 65536))
version_dir=lib/modules/$release
[[ $(realpath -e -- "$staged/ramdisk/$version_dir") == "$staged/ramdisk/$version_dir" ]]
module_bytes=$(du -sb -- "$staged/ramdisk" | cut -f1)
((module_bytes <= 67108864))

work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp --reflink=auto -- "$generic" "$work/generic.cpio.gz"
cp --reflink=auto -- "$fstab" "$work/fstab"
cp -a --reflink=auto -- "$staged/ramdisk" "$work/module-root"
modules=$work/module-root
[[ -s $modules/$version_dir/modules.load && -s $modules/$version_dir/modules.dep ]]
printf '%s  %s\n' "$generic_hash" "$work/generic.cpio.gz" "$fstab_hash" "$work/fstab" |
    sha256sum -c --strict --quiet
gzip -dc -- "$work/generic.cpio.gz" | head -c 134217729 > "$work/generic.raw"
archive_bytes=$(stat -c %s -- "$work/generic.raw")
((archive_bytes > 0 && archive_bytes <= 134217728))
trailer=$("$inspector" --android-trailer-offset "$work/generic.cpio.gz" "$compressed_bytes" "$archive_bytes" "$generic_hash")
[[ $trailer =~ ^[1-9][0-9]{0,8}$ ]]
((trailer < archive_bytes && trailer % 4 == 0))

{
    printf 'file /first_stage_ramdisk/fstab.qcom fstab 0644 0 0\n'
    find "$modules" -mindepth 1 -printf '%y %P\n' | sort > "$work/module-paths"
    while IFS=' ' read -r kind path; do
        case $kind:$path in
            d:lib|d:lib/modules|d:"$version_dir"|d:"$version_dir"/kernel|d:"$version_dir"/kernel/*)
                [[ $path =~ ^[A-Za-z0-9_+./-]+$ ]]
                printf 'dir /%s 0755 0 0\n' "$path" ;;
            f:"$version_dir"/modules.alias|f:"$version_dir"/modules.blocklist|f:"$version_dir"/modules.dep|\
            f:"$version_dir"/modules.load|f:"$version_dir"/modules.options|f:"$version_dir"/modules.softdep|\
            f:"$version_dir"/kernel/*.ko)
                [[ $path =~ ^[A-Za-z0-9_+./-]+$ ]]
                printf 'file /%s module-root/%s 0644 0 0\n' "$path" "$path" ;;
            *) echo "Unexpected first-stage module entry: $path" >&2; exit 1 ;;
        esac
    done < "$work/module-paths"
} > "$work/overlay.list"
(
    cd -- "$modules"
    find lib -type f -print0 | sort -z | xargs -0 sha256sum
) > "$work/ramdisk.sha256"
cmp -- "$staged/ramdisk.sha256" "$work/ramdisk.sha256"
(
    cd -- "$work"
    head -c "$trailer" generic.raw
    "$generator" -t 0 overlay.list
) > "$work/combined.cpio"
hash=$(sha256sum < "$work/combined.cpio")
bash "$here/prepare-first-stage.sh" combined "$inspector" "$work/combined.cpio" "${hash%% *}" "$work/result"
module_hash=$(sha256sum < "$work/ramdisk.sha256")
module_names=$(awk '
    { sub(/^.*\//, ""); sub(/\.ko$/, ""); gsub(/-/, "_") }
    length($0) > 55 || $0 !~ /^[A-Za-z0-9_]+$/ || seen[$0]++ { exit 1 }
    { print }
    END { if (NR == 0 || NR > 64) exit 1 }
' "$modules/$version_dir/modules.load" | jq -Rn '[inputs]')
jq --arg release_id "$release" --arg generic_sha256 "$generic_hash" --arg fstab_sha256 "$fstab_hash" \
    --arg module_ramdisk_sha256 "${module_hash%% *}" --argjson first_stage_module_names "$module_names" '
        . + {$release_id, $generic_sha256, $fstab_sha256, $module_ramdisk_sha256, $first_stage_module_names}
    ' "$work/result/android-ramdisk.json" > "$work/receipt.json"
mv -- "$work/receipt.json" "$work/result/android-ramdisk.json"
mv -T --no-clobber -- "$work/result" "$output"
test ! -e "$work/result"
