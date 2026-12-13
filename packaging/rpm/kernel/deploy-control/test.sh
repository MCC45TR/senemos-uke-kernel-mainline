#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
reject() {
    if "$@" >refusal 2>&1; then echo "Unexpected acceptance of $*" >&2; exit 1; fi
}
release=7.3.8-35-unstable
mkdir -p "$release" "root/usr/lib/modules/$release/kernel" "root/usr/lib/senemos/kernel-updates/$release"
install -m755 "$here/verify-installed" "$release/verify"
module="usr/lib/modules/$release/kernel/test.ko.zst"
manifest="usr/lib/senemos/kernel-updates/$release/modules.sha256"
echo module >"root/$module"
(cd "root/usr/lib/modules/$release"; sha256sum kernel/test.ko.zst) >"root/$manifest"
(cd root; sha256sum "$module" "$manifest") >"$release/SHA256SUMS"
"$release/verify" root
echo changed >>"root/$module"
reject "$release/verify" root
echo module >"root/$module"
cp "root/$module" "root/$module.extra"
reject "$release/verify" root
rm "root/$module"*
reject "$release/verify" root
reject "$here/prepare-worker.sh" bad /dev/null new-job
if [[ $# == 1 ]]; then
    spec=$(realpath -e "$1")
    "$here/split-spec.sh" "$spec" split
    reject "$here/split-spec.sh" split second
    grep -v "^bash .*kernel-module-signatures-contract.sh" "$spec" >drift
    reject "$here/split-spec.sh" drift rejected
    [[ ! -e second && ! -e rejected ]]
fi
echo 'Deployment controls passed'
