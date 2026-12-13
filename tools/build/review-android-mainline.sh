#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Offline text review only. Never write to an index, worktree or Git object store.
set -Eeuo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0 GIT_ALLOW_PROTOCOL=
umask 077
[[ $# == 6 && ! -e $6 && ! -L $6 ]] || {
    echo "Usage: $0 GIT_DIRECTORY BASE UPSTREAM_IN_ACK ACK STABLE NEW_OUTPUT" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(realpath -e -- "$1")
output=$(realpath -m -- "$6")
work=$(mktemp -d -- "$output.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
mkdir "$work"/{review,check}
g() { git -C "$repo" "$@"; }
commit() { g rev-parse --verify --end-of-options "$1^{commit}"; }
base=$(commit "$2")
upstream=$(commit "$3")
ack=$(commit "$4")
stable=$(commit "$5")
cd "$work"
bash "$here/compare-android-mainline.sh" "$repo" "$base" "$upstream" "$ack" "$stable" \
    > inventory 2> review/versions
# Only the difference from the upstream revision actually integrated in ACK.
# Object IDs in the inventory also account for paths reverted back to base.
awk -F '\t' 'NR>1 && $6!="upstream" {print}' inventory > candidates
g diff --no-color --no-ext-diff --no-textconv --no-renames --full-index \
    --src-prefix=a/ --dst-prefix=b/ --diff-algorithm=myers --unified=3 \
    --inter-hunk-context=0 "$upstream" "$ack" -- > delta.diff
printf 'path\thunk\told_range\tnew_range\tremoved\tadded\thook_lines\texport_lines\n' > review/hunks.tsv
# Use numbered scratch files. Never use unchecked diff paths for file output.
awk '
    BEGIN {OFS="\t"}
    function flush() {
        if (h) print name,h,old,newrange,removed,added,hooks,exports >> "review/hunks.tsv"
    }
    /^diff --git / {
        flush()
        if (out!="") close(out)
        if (NF!=4 || $3!~/^a[/]/ || $4!="b/" substr($3,3)) exit 1
        name=substr($3,3); h=0
        print name,++count > "mapping"
        out="patch." count
    }
    {if (!out) exit 1; print $0 > out}
    /^@@ / {
        flush(); old=$2; newrange=$3; h++
        added=removed=hooks=exports=0; next
    }
    h && /^-/ {removed++}
    h && /^[+]/ {
        added++
        if (/trace_android_|register_trace_android_|DECLARE_(RESTRICTED_)?HOOK[(]|trace\/hooks\//) hooks++
        if (/EXPORT_(TRACEPOINT_)?SYMBOL/) exports++
    }
    END {flush()}
' delta.diff
[[ -e mapping ]] || : > mapping
sort mapping > sorted
# Confirm the counts against Git itself, including paths with no text changes.
g diff --no-renames --no-ext-diff --no-textconv --diff-algorithm=myers --numstat "$upstream" "$ack" -- > numstat
awk -F "\t" '
    FILENAME==ARGV[1] { if (FNR>1) {plus[$1]+=$6; minus[$1]+=$5} ; next }
    { if (NF!=3 || $1!~/^[0-9]+$/ || $2!~/^[0-9]+$/ || $1!=plus[$3]+0 || $2!=minus[$3]+0) exit 1 }
' review/hunks.tsv numstat
cut -f1 sorted | cmp - <(cut -f1 candidates)
printf 'path\tstable_vs_ack\timport_vs_base\tcontext_check\tthree_way\tconflicts\n' > review/files.tsv
# Merge-file compares text in disposable files only. A clean result establishes
# no semantic, ABI, configuration, licensing or device compatibility.
check_patch() (
    cd check
    export GIT_CEILING_DIRECTORIES=$work
    git apply --check --whitespace=nowarn -- "../patch.$1" 2> ../apply.log
)
while IFS=$'\t' read -r path b u a s origin relation number; do
    [[ $path =~ ^[[:alnum:]_+./-]+$ && $path != /* && /$path/ != */../* &&
       /$path/ != */./* && $path != *//* && /$path/ != */.git/* && $origin != upstream ]]
    for entry in "$u" "$a" "$s"; do
        [[ $entry =~ ^(100644|100755|000000):[a-f0-9]{40}$ ]] || {
            echo "Review type or mode separately for $path" >&2; exit 1
        }
    done
    mkdir -p "check/$(dirname -- "$path")"
    if [[ ${s%:*} != 000000 ]]; then
        g cat-file blob "${s#*:}" > "check/$path"
        if [[ ${s%:*} == 100755 ]]; then chmod 755 "check/$path"; fi
    fi
    rc=0
    check_patch "$number" || rc=$?
    case $rc in
        0) context=clean ;;
        1) context=refused ;;
        *) cat apply.log >&2; exit "$rc" ;;
    esac
    imported=unchanged
    if [[ $u != "$b" ]]; then imported=changed; fi
    conflicts=0
    if [[ $a == "$s" ]]; then
        outcome=identical
    elif [[ $s == "$u" ]]; then
        [[ $context == clean ]] || { cat apply.log >&2; exit 1; }
        outcome=same-input
    elif [[ ${s%:*} != "${u%:*}" || ${a%:*} != "${u%:*}" ]]; then
        outcome=type-or-mode
    else
        g cat-file blob "${u#*:}" > upstream
        g cat-file blob "${a#*:}" > android
        git merge-file -p --diff3 -L stable -L imported -L android \
            "check/$path" upstream android > merged 2> merge.log || conflicts=$?
        if ((conflicts>127)); then
            cat merge.log >&2
            exit 1
        elif ((conflicts)); then
            outcome=conflict
        elif cmp -s merged "check/$path"; then
            outcome=already-present
        else
            outcome=text-clean
        fi
    fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$path" "$relation" "$imported" "$context" "$outcome" "$conflicts" >> review/files.tsv
done < <(paste candidates <(cut -f2 sorted))
mv -T --no-clobber review "$output"
[[ ! -e review ]]
