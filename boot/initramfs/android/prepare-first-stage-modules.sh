#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Stage the signed modules selected for a pinned Android first-stage ramdisk.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 8 ]] || {
    echo "Usage: ${0##*/} LINUX_TREE SIGNATURE_CHECK MODULE_ROOT MODULE_INVENTORY DER_CERT BOOT_MANIFEST LOAD_LIST NEW_OUTPUT" >&2
    exit 2
}
tree=$(realpath -e -- "$1")
checker=$(realpath -e -- "$2")
modules=$(realpath -e -- "$3")
inventory=$(realpath -e -- "$4")
certificate=$(realpath -e -- "$5")
manifest=$(realpath -e -- "$6")
load=$(realpath -e -- "$7")
output=$(realpath -m -- "$8")
[[ ! -e $output && ! -L $output ]]
release=$(jq -er 'select(.schema_version == 1 and .architecture == "aarch64") | .release_id |
                  select(test("^[0-9]+\\.[0-9]+\\.[0-9]+-[1-9][0-9]*-unstable$"))' "$manifest")
[[ ${modules##*/} == "$release" && -x $tree/scripts/extract-module-sig.pl ]]
for pair in "module_inventory_sha256:$inventory" "module_certificate_sha256:$certificate"; do
    field=${pair%%:*}
    expected=$(jq -er --arg field "$field" '.[$field] | select(test("^[0-9a-f]{64}$"))' "$manifest")
    printf '%s  %s\n' "$expected" "${pair#*:}" | sha256sum -c --strict --quiet
done

work=$(mktemp -d "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
target=$work/result/ramdisk/lib/modules/$release
mkdir -p -- "$target"
awk '
    $1 ~ /^#/ || NF == 0 { next }
    NF != 1 || length($1) > 240 || $1 !~ /^kernel\/([A-Za-z0-9_+-]+\/)*[A-Za-z0-9_+-]+\.ko\.zst$/ || seen[$1]++ { exit 1 }
    { print $1 }
    END { if (length(seen) == 0 || length(seen) > 64) exit 1 }
' "$load" > "$work/selected"
awk '
    NR == FNR { selected[$1] = 1; next }
    { sub(/:$/, "", $1) }
    $1 in selected {
        if (seen[$1]++) exit 1
        for (i = 2; i <= NF; i++) {
            if (!($i in selected)) {
                print "Missing first-stage dependency " $i " for " $1 > "/dev/stderr"
                exit 1
            }
        }
        for (i = 1; i <= NF; i++) sub(/\.zst$/, "", $i)
        printf "%s:", $1
        for (i = 2; i <= NF; i++) printf " %s", $i
        printf "\n"
    }
    END { if (length(seen) != length(selected)) exit 1 }
' "$work/selected" "$modules/modules.dep" > "$target/modules.dep"
sed 's/\.zst$//' "$work/selected" > "$target/modules.load"
awk '
    NR == FNR {
        sub(/^.*\//, ""); sub(/\.ko\.zst$/, ""); gsub(/-/, "_")
        if (names[$0]++) exit 1
        next
    }
    FILENAME == ARGV[2] && $1 == "alias" && $3 in names { print > aliases }
    FILENAME == ARGV[3] && $1 == "softdep" && $2 in names {
        for (i = 3; i <= NF; i++)
            if ($i != "pre:" && $i != "post:" && !($i in names)) exit 1
        print > softdeps
    }
' aliases="$target/modules.alias" softdeps="$target/modules.softdep" \
    "$work/selected" "$modules/modules.alias" "$modules/modules.softdep"
touch -- "$target/"modules.{alias,softdep,options,blocklist}

while IFS= read -r path; do
    input=$modules/$path
    [[ -f $input && $(realpath -e -- "$input") == "$input" ]]
    awk -v path="$path" '$2 == path && NF == 2 { print; count++ } END { if (count != 1) exit 1 }' \
        "$inventory" > "$work/module.sha256"
    (cd -- "$modules"; sha256sum -c --strict --quiet "$work/module.sha256")
    dest=$target/${path%.zst}
    mkdir -p -- "${dest%/*}"
    zstd -q -d -c -- "$input" > "$dest"
    elf=$(readelf -hW "$dest")
    grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' <<< "$elf"
    vermagic=$(modinfo -F vermagic "$dest")
    [[ ${vermagic%% *} == "$release" ]]
done < "$work/selected"

bash "$checker" "$tree" "$target" "$certificate"
(cd -- "$target"; find kernel -type f -print0 | sort -z | xargs -0 sha256sum) \
    > "$work/result/modules.sha256"
(cd -- "$work/result/ramdisk"; find lib -type f -print0 | sort -z | xargs -0 sha256sum) \
    > "$work/result/ramdisk.sha256"
mv -T --no-clobber "$work/result" "$output"
test ! -e "$work/result"
