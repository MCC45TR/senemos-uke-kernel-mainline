#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check a new kernel-devel recipe against an extracted SDK or export tree.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
run=$repo/tools/build/pc-devel-headers.sh
archive=$(realpath -e "$1")
sdk=$(realpath -e "$2")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
digests=$tmp/digests
printf '%s  uke-kernel-devel.tar.xz\n' "$(sha256sum <"$archive" |cut -d' ' -f1)" >"$digests"
bash "$run" "$digests" "$archive" "$sdk"
bad=0
reject() {
    if bash "$run" "$@" >"$tmp/log" 2>&1;then echo 'Accepted invalid SDK' >&2;exit 1;fi
    bad=$((bad+1))
}
reject "$digests" "$archive" "$tmp"
cat "$digests" "$digests" >"$tmp/duplicate"
reject "$tmp/duplicate" "$archive" "$sdk"
cp "$archive" "$tmp/bad"
printf x >>"$tmp/bad"
reject "$digests" "$tmp/bad" "$sdk"
tar -xOJf "$archive" uke-kernel-devel/headers.sha256 >"$tmp/headers"
while read -r _ file;do
    mkdir -p "$tmp/$(dirname "$file")"
    cp "$sdk/$file" "$tmp/$file"
done <"$tmp/headers"
while read -r _ file;do
    mv "$tmp/$file" "$tmp/kept"
    reject "$digests" "$archive" "$tmp"
    ln -s "$sdk/$file" "$tmp/$file"
    reject "$digests" "$archive" "$tmp"
    unlink "$tmp/$file"
    echo bad >"$tmp/$file"
    reject "$digests" "$archive" "$tmp"
    mv -f "$tmp/kept" "$tmp/$file"
done <"$tmp/headers"
bash "$run" "$digests" "$archive" "$tmp"
[[ $bad == 27 ]]
echo "Rejected $bad bad manifests, archives and SDKs"
