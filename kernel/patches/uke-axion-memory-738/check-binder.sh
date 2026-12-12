#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual source wrapper in isolation, including its failure path.
set -Eeuo pipefail
[[ $# == 1 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
tree=$(realpath -e -- "$1")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
for path in fs/fuse/inode.c drivers/android/binder{.c,_internal.h,_trace.h} \
        include/uapi/linux/android/binder.h fs/crypto/{keyring.c,fscrypt_private.h}; do
    install -Dm644 "$tree/$path" "$path"
    sha256sum "$path" >> original
done
verify_restore() {
    sha256sum -c --strict --quiet original
    [[ ! -e fs/crypto/uke-vold.h ]]
}
bash "$here/with-axion.sh" "$tmp" sha256sum -c --strict --quiet "$here/binder-android.sha256"
verify_restore
rc=0
bash "$here/with-axion.sh" "$tmp" bash -c 'exit 47' || rc=$?
[[ $rc == 47 ]]
verify_restore
while read -r digest path; do
    printf '\n' >> "$path"
    if bash "$here/with-axion.sh" "$tmp" touch unexpected >log 2>&1; then exit 1; fi
    [[ ! -e unexpected ]]
    grep -Fq "$path" log
    install -m644 "$tree/$path" "$path"
    verify_restore
done < <(cat "$here"/{binder-linux,fuse-linux}.sha256)
