#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# In the December build, retain the device mapper and Fedora payload checks
# at the original call site. Inspect Android in the actual systemd Image.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
proof=$(realpath -e -- "$1")
shared=$(realpath -e -- "$2")
file=$proof/boot/image/build-unified-proof.sh
[[ $(<"$proof/source-commit") == 592aaf4e0e5663bb26f577c06272f5a13d26d1f4 ]]
[[ $(<"$shared/source-commit") == f2cde1f158d431343243f58ab30f36e652771dca ]]
printf '%s  %s\n' 329467a0be5735ec1d0d9babcd4b41ef1362f03c4c8c056c3f788a1bc61da487 "$file" |
    sha256sum --check --strict --quiet
temp=$(mktemp -- "$file.XXXXXXXX")
trap 'rm -f -- "$temp"' EXIT
awk '
    /^if \[\[ -n .*UKE_UNIFIED_AXION_INPUT_DIR/ {stop++; next}
    !stop {print}
    END {if (stop != 1) exit 1}
' "$file" > "$temp"
cat >> "$temp" <<'CHECK'
[[ ! -v UKE_UNIFIED_AXION_INPUT_DIR && -n ${UKE_SHARED_ANDROID_BUILD_SOURCE:-} ]]
[[ -s $work/fedora.cpio.gz && ! -e $build/gms-preflight ]]
gzip -t "$work/fedora.cpio.gz"
mkdir "$build/gms-preflight"
cp -- "$work/link/modules.sha256" "$build/gms-preflight/"
printf '%s\n' "$release" "$source_commit" > "$build/gms-preflight/identity"
sha256sum < "$work/fedora.cpio.gz" | cut -d ' ' -f 1 > "$build/gms-preflight/fedora.sha256"
CHECK
bash -n "$temp"
chmod --reference="$file" "$temp"
mv -T -- "$temp" "$file"
