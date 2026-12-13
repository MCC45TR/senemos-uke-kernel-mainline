#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ $# != 3 || ! -d $3 ]]; then
    echo 'Usage: prepare-uke-el2-object-sources.sh SIGNED_31_SRPM SIGNED_31_CORE_RPM SOURCE_DIRECTORY' >&2
    exit 64
fi

source_rpm=$(realpath -e "$1")
core_rpm=$(realpath -e "$2")
output=$(realpath -e "$3")
here=$(cd -- "$(dirname -- "$0")/../.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

printf '%s  %s\n' \
    e1e38b9cd5e5fff6316e2fa16d2af188beb6977cb7f76fa3aacc2fad52ca59a5 "$source_rpm" \
    00c115d810b0020f7219433995e292d3e53cbd2e9ea5b17a5cc0a3fe6d75f932 "$core_rpm" |
    sha256sum --strict -c -

rpm2cpio "$source_rpm" | (
    cd "$work"
    cpio --quiet -id --no-absolute-filenames \
        './linux-7.3.5.tar.xz' './linux-7.3.6.tar.xz' \
        './senemos-native-profile-7.3.5.tar.xz' './senemos-uke-boot-recipe.tar.xz' \
        './uke-resident-keymaster-73540.tar.xz'
)
rpm2cpio "$core_rpm" | cpio --quiet -i --to-stdout './usr/lib/modules/7.3.6-31-unstable/config' > "$work/config"
printf '%s  %s\n' 9a4876c0c12100bbd6d1819f8bb489c3648e5d2b6e8cbb24181a0c8e98e277fd \
    "$work/config" | sha256sum --strict -c -

path=drivers/firmware/qcom/qcom_scm.c
mkdir -p "$work/tree/$(dirname "$path")"
tar -xJOf "$work/linux-7.3.5.tar.xz" "linux-7.3.5/$path" > "$work/old.c"
tar -xJOf "$work/linux-7.3.6.tar.xz" "linux-7.3.6/$path" > "$work/new.c"
tar -xJOf "$work/senemos-native-profile-7.3.5.tar.xz" \
    native-profile/patches/rtc/0001-uke-secure-rtc-offset.patch > "$work/rtc.patch"
tar -xJOf "$work/senemos-uke-boot-recipe.tar.xz" \
    boot-recipe/patches/rtc/0001-uke-secure-rtc-offset.patch > "$work/rtc-boot.patch"
cmp "$work/rtc.patch" "$work/rtc-boot.patch"
tar -xJOf "$work/uke-resident-keymaster-73540.tar.xz" \
    ./0001-qcom-scm-report-resident-uke-keymaster.patch > "$work/keymaster.patch"
tar -xJOf "$work/senemos-native-profile-7.3.5.tar.xz" \
    native-profile/src/rtc/uke-rtc-policy.h > "$work/uke-rtc-policy.h"
test -s "$work/uke-rtc-policy.h"

(
    cd "$work/tree"
    cp "$work/old.c" "$path"
    git apply --include="$path" --whitespace=error "$work/rtc.patch"
    git apply --whitespace=error "$work/keymaster.patch"
    git merge-file -p "$path" "$work/old.c" "$work/new.c" > "$work/replayed.c"
    printf '%s  %s\n' 26b5c72394018b35c81cdd70af592f52030c8de2e4664722103751c1c73a6d45 \
        "$work/replayed.c" | sha256sum --strict -c -
    code=0
    diff -u --label "a/$path" --label "b/$path" "$work/new.c" "$work/replayed.c" \
        > "$work/qcom-scm-parent-7.3.6-31.patch" || code=$?
    test "$code" = 1
    cp "$work/new.c" "$path"
    git apply --check --whitespace=error "$work/qcom-scm-parent-7.3.6-31.patch"
)

# These object-only builds use neither an embedded initramfs nor external certs.
sed -E '/^CONFIG_(INITRAMFS_SOURCE|SYSTEM_TRUSTED_KEYS)=/s/=.*$/=""/' \
    "$work/config" > "$work/baseline-observation.config"
install -m0644 "$work/baseline-observation.config" "$work/qcom-scm-parent-7.3.6-31.patch" \
    "$work/uke-rtc-policy.h" "$here"/kernel/patches/boot/uke-el2-observation/*.patch "$output/"
