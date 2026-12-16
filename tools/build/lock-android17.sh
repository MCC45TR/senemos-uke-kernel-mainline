#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Resolve an entire AOSP revision without downloading its project checkouts.
set -Eeuo pipefail
export LC_ALL=C
export GIT_TERMINAL_PROMPT=0
umask 077
[[ $# == 2 ]] || { echo "Usage: ${0##*/} android-17.0.0_r2|android-security-17.0.0_r4 NEW_DIRECTORY" >&2; exit 2; }
tag=$1
case "$tag" in
    android-17.0.0_r2)
        manifest=8946a827cad2f74782fc4aa96ce9196e56a40d15
        super=3fb532a2a1be9ce9a9899dad5803b4d07f83547f
        hash=1c1df7224276a574b9140508f9dbf40276c4581917bd5adb4d393a740ed7661b
        count=1089 ;;
    android-security-17.0.0_r4)
        manifest=c4acaea2c9a505ab55d7ea32aba876ecccaa5f36
        super=2a484b7703abe2b22c84a2a50769c5336f6f856f
        hash=d57bad45e3577a2a6b2f49b7dee8804ed59cd1d9b19cf6fcdfc639e911b3ebc9
        count=1087 ;;
    *) echo "Unknown source revision" >&2; exit 2 ;;
esac
parent=$(realpath -e -- "$(dirname -- "$2")")
out=$parent/$(basename -- "$2")
[[ ! -e $out && ! -L $out ]] || { echo "Output exists" >&2; exit 1; }
work=$(mktemp -d -- "$parent/.aosp-lock.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir files
remote=https://android.googlesource.com/platform
curl --proto '=https' -fsS --max-time 40 --max-filesize 524288 \
    "$remote/manifest/+/$manifest/default.xml?format=TEXT" | base64 -d > default.xml
printf '%s  default.xml\n' "$hash" | sha256sum --quiet -c -
git init --bare -q project
timeout 60s git --git-dir=project fetch --quiet --depth=1 --no-tags --no-recurse-submodules \
    "$remote/superproject" "$super"
[[ $(git --git-dir=project rev-parse FETCH_HEAD) == "$super" ]]
[[ $(git --git-dir=project show "$super:.supermanifest") == "platform/manifest refs/heads/$tag $manifest" ]]
git --git-dir=project ls-tree -r "$super" | awk '$1=="160000" && $2=="commit" {print $4, $3}' > revisions
# These two hashed source files use one project declaration per line.
# Preserve groups, copy/link elements and project names from the original.
awk -F '"' -v n="$count" -v tag="$tag" '
    NR == FNR {
        split($0, key, " ")
        if (key[1] in rev || length(key[2]) != 40 || key[2] ~ /[^a-f0-9]/) exit 1
        rev[key[1]]=key[2]
        entries++
        next
    }
    /^  <superproject / {next}
    /^ *fetch="\.\."/ {sub(/fetch="\.\."/, "fetch=\"https://android.googlesource.com/\"")}
    /^  <project / {
        path=$2
        project=$4
        if (!(path in rev) || $0 ~ /revision=/ || $0 !~ /^  <project path="/) exit 1
        sub(/<project /, "<project revision=\"" rev[path] "\" upstream=\"refs/tags/" tag "\" ")
        print path "\t" project "\t" rev[path] > "files/projects.tsv"
        delete rev[path]
        resolved++
    }
    {print}
    END {if (entries!=n || resolved!=n) exit 1}
' revisions default.xml > files/default.xml
[[ $(xmllint --nonet --xpath 'count(/manifest/project[string-length(@revision)=40])' files/default.xml) == "$count" ]]
printf '%s\n' "tag=$tag" "manifest=$manifest" "superproject=$super" "projects=$count" >files/source
(cd files; sha256sum default.xml projects.tsv source > SHA256SUMS)
mv -nT -- files "$out"
[[ ! -e files ]]
printf '%s projects pinned at %s\n' "$count" "$tag"
