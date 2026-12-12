#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Delay the shared proof link until the normal initramfs config is resolved.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
name=uke-shared-proof-order-738.patch
patch=$repo/kernel/patches/boot/$name
sources=$(realpath -e -- "$2")
[[ -d $sources && ! -e $3 && ! -L $3 && ! -e $sources/$name && ! -L $sources/$name ]]
sha=$(sha256sum < "$patch" | cut -d ' ' -f1)
scratch=$(mktemp)
trap 'rm -f -- "$scratch"' EXIT
awk -v name="$name" -v sha="$sha" '
    /^Source650:|uke-shared-proof-order-738/ {exit 1}
    /^Source649: uke-mipps-738.tar.xz$/ {
        print; print "Source650: " name; source++; next
    }
    /^bash "\$axion_layer\/stage.sh" "\$unified_proof_assets" "\$shared_senemos_producer"$/ {
        print
        print "echo " sha " \"%{SOURCE650}\" | sha256sum -c --strict"
        print "proof_hook=$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh"
        print "echo 64e45f06d9309e2e54d478303340c0ebe1782f0a60c7912232db656873f693ad \"$proof_hook\" | sha256sum -c --strict"
        print "git -C \"$unified_proof_assets\" apply --whitespace=error-all \"%{SOURCE650}\""
        print "echo fea3a6c13f54bdae319c47c549a9560093fa3504817f4acbfd6687a88569728f \"$proof_hook\" | sha256sum -c --strict"
        stage++
        next
    }
    {print}
    END {if (source!=1 || stage!=1) exit 1}
' "$1" > "$scratch"
install -m644 "$patch" "$sources/"
install -m644 "$scratch" "$3"
