#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Keep the pinned Google Binder scheduling change paired with its UAPI.
# Both Binder and fscrypt extend the existing C implementations.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
tree=$(realpath -e -- "$1")
shift
here=$(cd -- "$(dirname -- "$0")" && pwd)
(cd "$here"; sha256sum -c --strict --quiet SHA256SUMS)
cd "$tree"
echo '76a90751430e2edea6a291e84a3fdbb16110918d015903fbeb22638705abc84c  fs/crypto/keyring.c' | sha256sum -c --strict --quiet
[[ ! -e fs/crypto/uke-vold.h ]]
echo "aea981991fe3bd213c271de70e432a79b8fb5b093053644d31e12e39dd7295e5  fs/crypto/fscrypt_private.h" | sha256sum -c --strict --quiet
sha256sum --strict --quiet -c "$here/binder-linux.sha256"
sha256sum --strict --quiet -c "$here/fuse-linux.sha256"
sha256sum --strict --quiet -c "$here/ashmem-linux.sha256"
git apply --check --whitespace=error-all "$here/vold.patch" "$here/binder-priority.patch" "$here/fuse-feature.patch" "$here/ashmem.patch"
git apply --whitespace=error-all "$here/vold.patch" "$here/binder-priority.patch" "$here/fuse-feature.patch" "$here/ashmem.patch"
cleanup() {
    local status=$?
    trap - EXIT
    git apply --reverse --whitespace=error-all "$here/vold.patch" "$here/binder-priority.patch" "$here/fuse-feature.patch" "$here/ashmem.patch" || exit 42
    sha256sum --strict --quiet -c "$here/binder-linux.sha256" || exit 42
    sha256sum --strict --quiet -c "$here/fuse-linux.sha256" || exit 42
    sha256sum --strict --quiet -c "$here/ashmem-linux.sha256" || exit 42
    if [[ -f fs/crypto/uke-vold.h ]]; then
        cmp "$here/uke-vold.h" fs/crypto/uke-vold.h || exit 42
        unlink fs/crypto/uke-vold.h
    fi
    echo '76a90751430e2edea6a291e84a3fdbb16110918d015903fbeb22638705abc84c  fs/crypto/keyring.c' | sha256sum -c --strict --quiet || exit 42
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --strict --quiet -c "$here/binder-android.sha256"
sha256sum --strict --quiet -c "$here/fuse-enabled.sha256"
sha256sum --strict --quiet -c "$here/ashmem-android.sha256"
install -m644 "$here/uke-vold.h" fs/crypto/
# Only consumers inside this wrapper resolve their reference on the tree
# where staging/android/Kconfig exists. Never export this to later checks.
UKE_AXION_PREPARED_KCONFIG=1 "$@"
