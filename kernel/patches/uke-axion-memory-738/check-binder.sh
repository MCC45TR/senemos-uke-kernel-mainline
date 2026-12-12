#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual source wrapper in isolation, including its failure path.
set -Eeuo pipefail
[[ $# == 1 || ( $# == 2 && $2 == --check-uapi ) ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
tree=$(realpath -e -- "$1")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
for path in drivers/staging/{Kconfig,Makefile} include/linux/shmem_fs.h mm/{Kconfig,Makefile,memfd.c,shmem.c} \
        fs/fuse/inode.c drivers/android/binder{.c,_internal.h,_trace.h} \
        include/uapi/linux/android/binder.h fs/crypto/{keyring.c,fscrypt_private.h}; do
    install -Dm644 "$tree/$path" "$path"
    sha256sum "$path" >> original
done
verify_restore() {
    sha256sum -c --strict --quiet original
    [[ ! -e fs/crypto/uke-vold.h && ! -e drivers/staging/android/ashmem-legacy.c &&
       ! -e mm/memfd-ashmem-shim.c ]]
}
bash "$here/with-axion.sh" "$tmp" sha256sum -c --strict --quiet "$here/binder-android.sha256"
verify_restore
[[ ! -v UKE_AXION_PREPARED_KCONFIG ]]
bash "$here/with-axion.sh" "$tmp" env bash -eu -c '
    [[ $UKE_AXION_PREPARED_KCONFIG == 1 && -s drivers/staging/android/Kconfig ]]'
[[ ! -v UKE_AXION_PREPARED_KCONFIG ]]
verify_restore
if [[ ${2:-} == --check-uapi ]]; then
    # Compile against the exact UAPI staged for this build. No test executable
    # or header is installed on the tablet.
    bash "$here/with-axion.sh" "$tmp" gcc -std=gnu11 -Wall -Wextra -Werror -I. -fsyntax-only -x c - <<'C'
#include <stddef.h>
#include "drivers/staging/android/uapi/ashmem.h"
_Static_assert(sizeof(size_t) == 8, "64-bit Android ABI required");
_Static_assert(sizeof(struct ashmem_pin) == 8, "ashmem range");
_Static_assert(ASHMEM_GET_SIZE == 0x7704, "libcutils memfd probe");
_Static_assert(ASHMEM_SET_SIZE == 0x40087703U, "native size");
_Static_assert(ASHMEM_SET_PROT_MASK == 0x40087705U, "native protection");
_Static_assert(ASHMEM_GET_FILE_ID == 0x8008770bU, "native file identifier");
C
    verify_restore
fi
rc=0
bash "$here/with-axion.sh" "$tmp" bash -c 'exit 47' || rc=$?
[[ $rc == 47 ]]
verify_restore
while read -r _ path; do
    printf '\n' >> "$path"
    if bash "$here/with-axion.sh" "$tmp" touch unexpected >log 2>&1; then exit 1; fi
    [[ ! -e unexpected ]]
    grep -Fq "$path" log
    install -m644 "$tree/$path" "$path"
    verify_restore
done < <(cat "$here"/{binder-linux,fuse-linux,ashmem-linux}.sha256)
