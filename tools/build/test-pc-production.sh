#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# PC-only. Use an isolated state directory and a real, locally pinned source.
set -Eeuo pipefail
umask 077
[[ $# == 2 && $EUID != 0 && $(uname -m) == x86_64 ]]
here=$(dirname "$(realpath -e "$0")")
settings=$(realpath -e "$1")
scratch=$(mktemp -d "$2/test-full.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$scratch"' EXIT
cd "$scratch"
install -m600 "$settings" pc-production.env
# shellcheck disable=SC1091
source ./pc-production.env
state=$scratch/.senemos-arm64
mkdir -m700 "$state" "$state/production"
echo senemos-private-arm64-v1 >"$state/.owner"
echo senemos-production-v1 >"$state/production/.owner"
echo "old" >"$state/production/check"
echo 41 >"$state/last-rpm-7.3.8"
run() { bash "$here/pc-senemos.sh" "$scratch" "$@"; }
refuse() {
    if run "$@" >refused 2>&1; then echo "Unexpected success $*" >&2;exit 1;fi
    [[ $(<"$state/production/check") == old && $(<"$state/last-rpm-7.3.8") == 41 ]]
    [[ -z $(find "$state" -maxdepth 1 -name 'full.*' -print -quit) ]]
}
(
    export XDG_CACHE_HOME="$scratch/cache"
    mkdir -p "$XDG_CACHE_HOME/uke-build"
    echo retain >"$XDG_CACHE_HOME/uke-build/input"
    if bash "$here/pc-cache.sh" before 8388608 2>failure;then exit 1;fi
    grep -Fq "Insufficient cache budget" failure
    [[ $(<"$XDG_CACHE_HOME/uke-build/input") == retain ]]
    bash "$here/pc-cache.sh" before 1024
    bash "$here/pc-cache.sh" after
)
run --help >usage
grep -q -- --check-production usage
refuse --other
echo "export SENEMOS_VM_DIGEST=broken" >>pc-production.env
refuse --check-production
grep -Fq "VM fixture digest mismatch" refused
install -m600 "$settings" pc-production.env
refuse --production fixture
refuse --production "$SRPM" bad
refuse --check-production "$SRPM" "$(printf %064d 0)"
grep -Fq 'Source digest mismatch' refused
refuse --verify-production
grep -Fq "No complete local production result" refused
SENEMOS_SOURCE=/ refuse --production
grep -Fq 'prepared-tree overrides' refused
exec 8<"$state"
flock -n 8
refuse --production
grep -Fq 'Build in progress' refused
exec 8<&-
run --check-production
[[ $(<"$state/production/check") == old && $(<"$state/last-rpm-7.3.8") == 41 ]]
[[ -z $(find "$state" -maxdepth 1 -name 'full.*' -print -quit) ]]
rustc --edition 2024 -Dwarnings --test "$here/pc-payload-audit.rs" -o audit
./audit
echo 'PASS full input pin, toolchain, offline isolation, lock and previous output retention'
