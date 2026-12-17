#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# One offline transfer. Keep host/ on the PC and device/ in the temporary
# RAM boot only. Remove the entire generated directory after the transfer.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && $# == 1 && $(uname -sm) == 'Linux x86_64' ]] || exit 2
parent=$(realpath -e -- "$1")
[[ $parent == "$1" && -d $parent && $(stat -fc %T "$parent") == tmpfs &&
   $(stat -c '%u:%a' "$parent") == "$EUID:700" ]] || {
    echo "Provide an absolute private 0700 tmpfs directory" >&2
    exit 1
}
dir=$(mktemp -d -- "$parent/pair.XXXXXXXX")
trap 'find "$dir" -depth -delete' EXIT
cd "$dir"
for role in device host; do
    mkdir "$role"
    auth=clientAuth
    if [[ $role == device ]]; then auth=serverAuth; fi
    openssl req -new -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -noenc \
        -keyout "$role/local.key" -out "$role/local.pem" -days 1 -subj "/CN=uke-offline-$role" \
        -addext "basicConstraints=critical,CA:FALSE" -addext "extendedKeyUsage=$auth"
done
cp device/local.pem host/peer.pem
cp host/local.pem device/peer.pem
chmod 0600 host/* device/*
printf '%s\n' "$dir"
trap - EXIT
