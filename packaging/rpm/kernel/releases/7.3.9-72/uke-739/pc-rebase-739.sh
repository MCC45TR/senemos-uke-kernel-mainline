#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply the kernel.org stable delta to a prepared, private development tree.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $EUID != 0 ]]
tree=$(realpath -e "$1")
archive=$(realpath -e "$2")
[[ -d $tree && -O $tree && $tree != / && -f $archive ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
# Copy the small delta before verification to pin the bytes we apply.
cp -- "$archive" "$work/delta.xz"
cd "$work"
echo 'd46074599e26a35fcf8b7490d3cb80b4206720061851f24d2eb5a619b61265f2  delta.xz' | sha256sum --quiet -c -
xz -dc delta.xz >delta
git apply --numstat delta | cut -f3 | sort -u >paths
[[ $(wc -l <paths) == 503 ]]
cd "$tree"
exec 9<.
flock -nx 9
fingerprint() {
    xargs -d '\n' sha256sum -- <"$work/paths" | sha256sum | cut -d' ' -f1
}
# Both states include the earlier fs_struct backport, identical to 7.3.9.
# The DWC3 sources differ before and after the cumulative OSS layer.
case $(fingerprint) in
    eea8efd2d6ea94c336b330fd1d5498636e0229585efa782cd1aed0e47b25cfaa)
        expected=15ffe64e213abec9bda3cb9daab8a7be70f6d383b80ce44f718f0f9354c9b35f ;;
    3afa80ef0a096495cad5ffe33b0ed2f7ca6a7780cb03b076a5eda52e201d906c)
        expected=e7e10597f3232805d06d3e24a87971af41ca54dd64a30d064d298a3850ecde39 ;;
    0199b7f40c0ebf5e08c454e26ab417a84021726a1d87d8cab8f9c5307a41575f)
        expected=2a0f5b50caaf554397462fdf133b0bc0dbcdb9ba8982cc74c4b771d365c5b57e ;;
    *) echo 'Unexpected contents in the 503 stable update paths' >&2; exit 1 ;;
esac
apply=(git apply --exclude=fs/fs_struct.c --whitespace=error-all)
"${apply[@]}" --check "$work/delta"
"${apply[@]}" "$work/delta"
[[ $(fingerprint) == "$expected" ]]
echo 'Linux 7.3.9 stable update verified across 503 paths'
