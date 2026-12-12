#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare tree entries without fetching blobs or assuming the Makefile version
# identifies all upstream merges. The caller supplies the reviewed upstream tip.
set -Eeuo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1
[[ $# == 5 ]] || {
    echo "Usage: $0 GIT_DIRECTORY BASE UPSTREAM_IN_ACK ACK STABLE" >&2
    exit 2
}
cd -- "$1"
resolve() { git rev-parse --verify --end-of-options "$1^{commit}"; }
base=$(resolve "$2")
tip=$(resolve "$3")
ack=$(resolve "$4")
stable=$(resolve "$5")
[[ $(git merge-base --all "$stable" "$ack") == "$base" ]]
git merge-base --is-ancestor "$base" "$tip"
git merge-base --is-ancestor "$tip" "$ack"
printf 'base=%s upstream=%s ack=%s stable=%s\n' "$base" "$tip" "$ack" "$stable" >&2
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
# Include a path even if the Android changes reverted an upstream edit.
for rev in "$tip" "$ack" "$stable"; do
    git diff --no-renames --no-ext-diff --no-abbrev --raw "$base" "$rev" > "$tmp/$rev"
done
awk -F '\t' -v tip="$tmp/$tip" -v ack="$tmp/$ack" -v stable="$tmp/$stable" '
    BEGIN {OFS="\t"}
    {
        if (NF!=2 || split($1,fields," ")!=5) exit 1
        path=$2
        base[path]=substr(fields[1],2) ":" fields[3]
        val[FILENAME,path]=fields[2] ":" fields[4]
        if (FILENAME==tip || FILENAME==ack) paths[path]=1
    }
    function at(f,p) {return ((f,p) in val) ? val[f,p] : base[p]}
    END {
        for (p in paths) {
            b=base[p]; u=at(tip,p); a=at(ack,p); s=at(stable,p)
            print p,b,u,a,s,(a==u?"upstream":a==b?"reverted":"ack"),
                  (s==a?"identical":s==b?"unchanged":"diverged")
        }
    }' "$tmp/$tip" "$tmp/$ack" "$tmp/$stable" | sort > "$tmp/result"
printf 'path\tbase\tupstream_in_ack\tack\tstable\torigin\tstable_vs_ack\n'
cat "$tmp/result"
