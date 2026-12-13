#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Add the Uke GEM policy after the cumulative mount and default wrappers.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2;exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd -P)
name=uke-gem-wc-738
sources=$(realpath -e -- "$2")
[[ -f $1 && -d $sources && ! -e $3 && ! -L $3 ]]
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
(
    cd "$repo/kernel/patches/drm/msm/$name"
    sha256sum -c --strict SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } | sort >"$tmp/expected"
    find . -mindepth 1 -printf '%P\n' | sort | cmp - "$tmp/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$repo/kernel/patches/drm/msm" -cJf "$tmp/$name.tar.xz" "$name"
sha=$(sha256sum <"$tmp/$name.tar.xz" | cut -d ' ' -f1)
awk -v sha="$sha" -v name="$name" '
    /^Source651:/ || /uke-gem-wc-738|gem_wc_assets/ {exit 1}
    /^Source650: uke-shared-proof-order-738.patch$/ {
        print; print "Source651: " name ".tar.xz"; source++; next
    }
    /^\(cd "\$gem_wcn_defaults_assets"; sha256sum -c --strict SHA256SUMS\)$/ {
        print
        print "gem_wc_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE651}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE651}\" -C \"$PWD/native-generated\""
        stage++; next
    }
    /bash "\$gem_folio_assets\/build-with-uke-gem-folio-policy.sh"/ {gem++}
    /bash "\$msm_lifetime_assets\/build-with-retention.sh"/ {fb++}
    /bash "\$gem_wcn_defaults_assets\/with-defaults.sh"/ {
        if(gem != 1 || fb != 1)exit 1
        print; print "        bash \"$gem_wc_assets/with-gem-wc.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /[.]publication [+=]+ \{iris_ddr_continuity_archive_sha256:/ {
        print
        print "    | .publication += {gem_wc_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    {print}
    END {if(source!=1 || stage!=1 || gem!=1 || fb!=1 || wrapper!=1 || receipt!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
