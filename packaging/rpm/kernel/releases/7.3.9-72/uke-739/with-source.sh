#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
assets=$(dirname "$(realpath -e "$0")")
cd "$1"
shift
export GIT_CEILING_DIRECTORIES="$(dirname "$PWD")"
vrr=$assets/uke-vrr-live-738
tmp=$(mktemp -d)
floor=0
if [[ $1 == --floor ]];then
    shift
    floor=1
    sha256sum --quiet --strict -c "$vrr/before.sha256"
    cut -c67- "$vrr/before.sha256" >"$tmp/files"
else
    cp "$assets/paths" "$tmp/files"
fi
xargs -d '\n' sha256sum <"$tmp/files" >"$tmp/original"
mkdir "$tmp/source"
xargs -d '\n' cp -p --parents -t "$tmp/source" -- <"$tmp/files"
restore() {
    local rc=$?
    trap - EXIT
    cp -ap "$tmp/source/." . || exit 44
    sha256sum --quiet --strict -c "$tmp/original" || exit 44
    rm -rf -- "$tmp"
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT TERM HUP
if ((floor));then
    git apply --whitespace=error-all "$vrr/floor.patch"
    CC=gcc bash "$vrr/check.sh" "$PWD"
else
    # The boot recipe applies the two PID 1 patches later. Validate their
    # exact result now and return the original file to that recipe.
    [[ $1 == --proof && -d $2/kernel/patches/fs ]]
    fs=$(realpath -e "$2/kernel/patches/fs")
    shift 2
    echo '317fc88640b9a07401079f5c466a698afa0adad2b918e90c66c7feb875c85395  fs/fs_struct.c' | sha256sum --strict -c -
    git apply --whitespace=error-all "$fs/0001-fs-move-userspace-init-fs-on-pivot-root.patch" \
        "$fs/0002-fs-preserve-pid1-shared-filesystem-state.patch"
    echo '17088cc2668e13e5cf5b0427c9781aa7517efe52c429feed3ccd411ea7bbe197  fs/fs_struct.c' | sha256sum --strict -c -
    bash "$assets/pc-rebase-739.sh" "$PWD" "$assets/patch-7.3.8-9.xz"
    cp -p -- "$tmp/source/fs/fs_struct.c" fs/fs_struct.c
fi
xargs -d '\n' sha256sum <"$tmp/files" >"$tmp/changed"
"$@"
sha256sum --quiet --strict -c "$tmp/changed"
