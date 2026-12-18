#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
[[ $EUID != 0 && ( $# == 0 || ( $# == 3 && -x $1 &&
    -x $2/apex/com.android.runtime/bin/linker64 && -f $2/generated/ld.config.txt &&
    -x $2/system/bin/canvas-test && -f $2/app/tests.dex && -f $2/abi && -x $3 ) ) ]]
tmp=$(mktemp -d /tmp/uke-zygote.XXXXXXXX)
runtime=
cleanup() {
    if [[ -n $runtime ]]; then find "$runtime" -depth -delete; fi
    find "$tmp" -depth -delete
}
trap cleanup EXIT
if [[ $# == 3 ]]; then
    # Only the disposable copy needs to be readable by the mapped child.
    # Require a reflink rather than duplicating a full Android test tree.
    original=$(realpath -e "$2")
    runtime=$(mktemp -d "$(dirname "$original")/.boot-test.XXXXXXXX")
    cp -a --reflink=always "$original"/{abi,apex,app,generated,system} "$runtime/"
    find "$runtime" -mindepth 1 -type d -exec chmod 755 {} +
    find "$runtime" -type f -exec chmod a+r {} +
    chmod 755 "$runtime/system/bin/canvas-test"
    install -m555 "$(realpath -e "$1")" "$tmp/qemu"
    set -- "$tmp/qemu" "$runtime" "$(realpath -e "$3")"
fi
here=$(dirname "$0")
mapfile -t ids < <(unshare --map-root-user --map-auto -- \
    awk '$1 == 1 && $3 > 1000 {print $2 + 999}' /proc/self/{uid,gid}_map)
[[ ${#ids[@]} == 2 ]]
read -ra qt <<<"$(pkg-config --cflags --libs Qt6Widgets Qt6DBus)"
c++ -std=c++20 -Wall -Wextra -Werror -O2 -fPIC "$here/zygote.cpp" -o "$tmp/client" "${qt[@]}"
XDG_RUNTIME_DIR="$tmp" timeout -k 2 50 "$tmp/client" "${ids[@]}" "$@"
