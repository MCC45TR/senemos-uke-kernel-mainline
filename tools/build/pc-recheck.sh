#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
[[ $# == 4 ]]
here=$(dirname "$(realpath -e "$0")")
result=$1/production
work=$2
srpm=$3
sha=$4
key=$(<"$1/production-keys/fingerprint")
[[ $key =~ ^[A-F0-9]{40}$ && $key == "$(<"$result/fingerprint")" ]]
cd "$result"
printf '%s  %s\n' "$sha" "${srpm##*/}" |cmp - source.sha256
sha256sum rpms/*.rpm kernel.release inventory source.sha256 fingerprint signing.asc boot-test.log |cmp - SHA256SUMS
[[ $(find rpms -mindepth 1|wc -l) == 5 && -z $(find rpms -type l -print -quit) ]]
mkdir "$work/review"
env -u LD_LIBRARY_PATH bash "$here/pc-payload.sh" "$result/rpms" "$srpm" "$sha" "$result/signing.asc" "$key" "$work/review" verify
cmp "$work/review/inventory" inventory
cmp "$work/review/kernel.release" kernel.release
bash "$here/pc-audit.sh" "$work/review"
env -u LD_LIBRARY_PATH bash "$here/pc-smoke.sh" "$work/review" "$(<kernel.release)"
