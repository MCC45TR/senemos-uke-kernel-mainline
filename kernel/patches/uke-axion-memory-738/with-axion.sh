#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# fscrypt is C-only in this tree. Keep the Android 6.1 compatibility code
# local to the pinned Uke kernel build, outside mainline headers.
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
git apply --check --whitespace=error-all "$here/vold.patch"
git apply --whitespace=error-all "$here/vold.patch"
cleanup() {
    local status=$?
    trap - EXIT
    git apply --reverse --whitespace=error-all "$here/vold.patch" || exit 42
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
install -m644 "$here/uke-vold.h" fs/crypto/
"$@"
