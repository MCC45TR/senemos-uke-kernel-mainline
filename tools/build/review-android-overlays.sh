#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# PC only. Inventory candidate edits, never apply patches or run archive scripts.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_DEFAULTS XZ_OPT
umask 077
[[ $# == 4 && $3 =~ ^[0-9a-f]{64}$ && ! -e $4 && ! -L $4 ]] || {
    echo "Usage: $0 ACK_FILES_TSV RPM_DIR SUBMITTED_MEMBERS_SHA256 NEW_DIRECTORY" >&2
    exit 2
}
review=$(realpath -e -- "$1")
rpm=$(realpath -e -- "$2")
members=$rpm/submitted-members.tsv
output=$(realpath -m -- "$4")
digest() { sha256sum <"$1" | cut -d' ' -f1; }
[[ $(digest "$members") == "$3" ]]
awk -F '\t' '
    NF != 2 || $1 !~ /^[a-zA-Z0-9_+@.-]+$/ || $1 ~ /^[.]+$/ ||
    $2 !~ /^[0-9a-f]{64}$/ || seen[$1]++ {exit 1}
    END {if (!NR) exit 1}
' "$members"
awk -F '\t' '
    NR==1 {if ($0!="path\tstable_vs_ack\timport_vs_base\tcontext_check\tthree_way\tconflicts") exit 1; next}
    NF!=6 || $1=="" || seen[$1]++ {exit 1}
    END {if (!NR) exit 1}
' "$review"
work=$(mktemp -d -- "$output.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir result
printf '%s\n' "$3" >result/members.sha256
digest "$review" >result/review.sha256
: >paths
: >expected
parser=$work/list.awk
export parser review
cat >list.awk <<'AWK'
BEGIN {FS="\t"; name=ENVIRON["archive"]; patch=ENVIRON["TAR_FILENAME"]}
NR==FNR {if (NR>1) wanted[$1]=1; next}
function record(path) {
    if (path=="/dev/null") return
    sub(/^[ab]\//, "", path)
    sub(/^\.\//, "", path)
    if (path in wanted) selected[path]=1
}
# Check both sides, including deletion, rename and mode-only Git diffs.
/^diff --git / {split($0,fields," "); record(fields[3]); record(fields[4]); headers++}
/^--- / {old=substr($1,5); at=FNR; next}
/^\+\+\+ / && at && FNR==at+1 {record(old);record(substr($1,5));headers++}
END {
    print name "\t" patch "\t" (headers ? "headers" : "inspect")
    for (p in selected) print name "\t" patch "\t" p "\toverlap"
}
AWK
export archive
while IFS=$'\t' read -r archive sha; do
    if [[ $archive == *.spec ]]; then file=$rpm/SPECS/$archive; else file=$rpm/SOURCES/$archive; fi
    [[ -f $file && ! -L $file && $(digest "$file") == "$sha" ]] || exit 1
    if [[ $archive =~ ^(linux-[0-9]+[.][0-9]+[.][0-9]+|uke-linux-[0-9]+-stable-rebase)[.]tar[.]xz$ ]]; then
        continue
    fi
    case $archive in
        *.patch|*.diff)
            printf '%s\t%s\n' "$archive" - >>expected
            TAR_FILENAME=- awk -f "$parser" "$review" - <"$file" >>paths ;;
        *.tar.xz)
            tar -tJf "$file" | awk '/[.](patch|diff)$/ {
                if ($0 !~ /^[[:alnum:]_.,+@\/:-]+$/ || duplicate[$0]++) exit 1
                print
            }' >list
            [[ -s list ]] || continue
            awk -v a="$archive" '{print a "\t" $0}' list >>expected
            # Only the fixed reader receives the member stream on stdin.
            # shellcheck disable=SC2016
            tar -xJf "$file" --no-recursion --verbatim-files-from -T list \
                --to-command='exec awk -f "$parser" "$review" -' >>paths ;;
    esac
done <"$members"
[[ -s expected ]]
awk -F '\t' 'NF==3' paths | sort >result/patches.tsv
cut -f1,2 result/patches.tsv | cmp - <(sort expected)
# The same patch may be carried by several producers. Hash its exact bytes
# independently of the archive name and count duplicates once per path.
awk -F '\t' 'NF==4 { print $3 "\t" $1 "\t" $2 }' paths | sort -u >hits
declare -A hashes=()
while IFS=$'\t' read -r path archive member; do
    key=$archive/$member
    if [[ ! -v hashes[$key] ]]; then
        if [[ $member == - ]]; then
            hashes[$key]=$(digest "$rpm/SOURCES/$archive")
        else
            hashes[$key]=$(tar -xOJf "$rpm/SOURCES/$archive" --no-recursion -- "$member" | sha256sum | cut -d' ' -f1)
        fi
    fi
    printf '%s\t%s\t%s\t%s\n' "$path" "$archive" "$member" "${hashes[$key]}"
done <hits >links
awk -F '\t' 'FILENAME==ARGV[1] {n[$1]++; if (!seen[$1,$4]++) uniq[$1]++; next}
    FNR==1 {print $0 "\tcandidate_copies\tdistinct_patch_hashes";next}
    {print $0 "\t" (n[$1]+0) "\t" (uniq[$1]+0)}
' links "$review" >result/files.tsv
printf 'path\tsource\tmember\tpatch_sha256\n' >result/overlap.tsv
cat links >>result/overlap.tsv
mv -T --no-clobber result "$output"
[[ ! -e result ]]
