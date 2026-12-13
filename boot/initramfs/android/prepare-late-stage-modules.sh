#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Verify the full Android module closure and stage only the late modules.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 8 ]] || {
    printf 'Usage: %s LINUX_TREE SIGNATURE_CHECK MODULE_ROOT MODULE_INVENTORY DER_CERT BOOT_MANIFEST LOAD_LIST NEW_OUTPUT\n' "${0##*/}" >&2
    exit 64
}
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
manifest=$(realpath -e -- "$6")
output=$(realpath -m -- "$8")
[[ ! -e $8 && ! -L $8 ]]
release=$(jq -er '.release_id | select(test("^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$"))' "$manifest")
work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
jq -er --arg release "$release" '
    .android_bootstrap | select(.release_id == $release) |
    .first_stage_module_names | select(type == "array" and length > 0 and length == (unique | length)) |
    .[] | select(test("^[A-Za-z0-9_]+$"))
' "$manifest" > "$work/first-stage"
[[ $(wc -l < "$work/first-stage") == "$(jq -er '.android_bootstrap.first_stage_module_names | length' "$manifest")" ]]
bash "$here/prepare-first-stage-modules.sh" "${@:1:7}" "$work/stage"
target=$work/stage/ramdisk/lib/modules/$release
cd -- "$target"

# Use canonical module names when comparing paths from depmod and the manifest.
awk '
    NR == FNR { early[$0] = 1; next }
    {
        name = $0; sub(/^.*\//, "", name); sub(/\.ko$/, "", name); gsub(/-/, "_", name)
        if (name in early) print $0 "\t" name
    }
' "$work/first-stage" modules.load > "$work/resident"
awk '
    FILENAME == ARGV[1] { resident[$1] = 1; next }
    !($0 in resident) { print }
' "$work/resident" modules.load > modules.load.new
[[ -s modules.load.new ]]
awk '
    FILENAME == ARGV[1] { resident[$1] = 1; next }
    { path = $1; sub(/:$/, "", path) }
    !(path in resident) {
        printf "%s:", path
        for (i = 2; i <= NF; ++i) if (!($i in resident)) printf " %s", $i
        print ""
    }
' "$work/resident" modules.dep > modules.dep.new
awk '
    FILENAME == ARGV[1] { resident[$2] = 1; next }
    !($3 in resident) { print }
' "$work/resident" modules.alias > modules.alias.new
awk '
    FILENAME == ARGV[1] {
        name = $0; sub(/^.*\//, "", name); sub(/\.ko$/, "", name); gsub(/-/, "_", name)
        order[name] = FNR
        next
    }
    FILENAME == ARGV[2] { resident[$2] = 1; next }
    !($2 in resident) {
        group = ""; previous = ""; options = ""
        for (i = 3; i <= NF; ++i) {
            if ($i == "pre:" || $i == "post:") {
                group = $i
            } else if ($i in resident) {
                if (group != "pre:") exit 1
            } else {
                if (!(($i in order) && ($2 in order)) ||
                    (group == "pre:" && order[$i] >= order[$2]) ||
                    (group == "post:" && order[$i] <= order[$2])) exit 1
                if (group != previous) options = options " " group
                options = options " " $i
                previous = group
            }
        }
        if (options != "") print $1 " " $2 options
    }
' modules.load.new "$work/resident" modules.softdep > modules.softdep.new
for name in load dep alias softdep; do mv -T -- "modules.$name.new" "modules.$name"; done
while IFS=$'\t' read -r path name; do
    rm -- "$path"
    printf '%s\n' "$name"
done < "$work/resident" > modules.preloaded
sort -u -o modules.preloaded modules.preloaded
(find kernel -type f -print0 | sort -z | xargs -0 sha256sum) > "$work/stage/modules.sha256"
(cd -- "$work/stage/ramdisk"; find lib -type f -print0 | sort -z | xargs -0 sha256sum) > "$work/stage/ramdisk.sha256"
mv -T --no-clobber -- "$work/stage" "$output"
[[ ! -e $work/stage ]]
