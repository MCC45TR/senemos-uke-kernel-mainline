#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
[[ $EUID != 0 && ( $# == 0 || ( $# == 3 && -x $1 &&
    -x $2/apex/com.android.runtime/bin/linker64 && -f $2/generated/ld.config.txt &&
    -d $2/system/lib64 && -x $3 ) ) ]]
if [[ $# == 3 ]]; then
    set -- "$(realpath -e "$1")" "$(realpath -e "$2")" "$(realpath -e "$3")"
fi
tmp=$(mktemp -d /tmp/uke-zygote.XXXXXXXX)
trap 'find "$tmp" -depth -delete' EXIT
here=$(dirname "$0")
mapfile -t ids < <(unshare --map-root-user --map-auto -- \
    awk '$1 == 1 && $3 > 1000 {print $2 + 999}' /proc/self/{uid,gid}_map)
[[ ${#ids[@]} == 2 ]]
read -ra qt <<<"$(pkg-config --cflags --libs Qt6Widgets Qt6DBus)"
c++ -std=c++20 -Wall -Wextra -Werror -O2 -fPIC "$here/zygote.cpp" -o "$tmp/client" "${qt[@]}"
XDG_RUNTIME_DIR="$tmp" timeout -k 2 50 "$tmp/client" "${ids[@]}" "$@"
