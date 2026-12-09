#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail

if [[ $# != 1 || -e $1 || -L $1 ]]; then
    printf 'Usage: %s NEW_BUILD_DIRECTORY\n' "${0##*/}" >&2
    exit 2
fi

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
destination=$(realpath -m -- "$1")
build_dir=$(mktemp -d -- "${destination%/*}/.uke-kernel-devel.XXXXXXXX")
trap 'find "$build_dir" -depth -delete' EXIT
cp -a -- "$source_dir/." "$build_dir/"

# The generated modpost headers describe the ARM64 target.
cd -- "$build_dir"
hostcc=${HOSTCC:-gcc}
"$hostcc" -O2 -std=gnu11 -Iscripts/include -o scripts/basic/fixdep scripts/basic/fixdep.c
"$hostcc" -O2 -std=gnu11 -Iscripts/include -o scripts/mod/modpost \
    scripts/mod/{modpost,file2alias,sumversion,symsearch}.c
"$hostcc" -O2 -std=gnu11 -Iscripts/include -Itools/include/uapi \
    -o scripts/sign-file scripts/sign-file.c -lcrypto

cd -- "$source_dir"
mv -nT -- "$build_dir" "$destination"
[[ ! -e $build_dir ]]
trap - EXIT
