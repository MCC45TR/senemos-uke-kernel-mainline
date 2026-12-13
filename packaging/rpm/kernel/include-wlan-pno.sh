#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Add the ath11k WoWLAN changes to the cumulative Uke source build.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2;exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd -P)
name=uke-wlan-pno-738
sources=$(realpath -e -- "$2")
[[ -f $1 && -d $sources && ! -e $3 && ! -L $3 ]]
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
(
    cd "$repo/kernel/patches/net/wireless/ath11k/$name"
    sha256sum -c --strict SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } | sort >"$tmp/expected"
    find . -mindepth 1 -printf '%P\n' | sort | cmp - "$tmp/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$repo/kernel/patches/net/wireless/ath11k" -cJf "$tmp/$name.tar.xz" "$name"
sha=$(sha256sum <"$tmp/$name.tar.xz" | cut -d ' ' -f1)
awk -v sha="$sha" -v name="$name" '
    /^Source652:/ || /uke-wlan-pno-738|wlan_pno_assets/ {exit 1}
    /^Source651: uke-gem-wc-738.tar.xz$/ {
        print; print "Source652: " name ".tar.xz"; source++; next
    }
    /^tar -xJf "%\{SOURCE651\}" -C "\$PWD\/native-generated"$/ {
        print
        print "wlan_pno_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE652}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE652}\" -C \"$PWD/native-generated\""
        stage++; next
    }
    /bash "\$wcn6750_beacon_assets\/with-wcn6750-beacon.sh"/ {beacon++}
    /bash "\$gem_wc_assets\/with-gem-wc.sh"/ {
        if (beacon != 1) exit 1
        print; print "        bash \"$wlan_pno_assets/with-pno.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /[.]publication [+=]+ \{gem_wc_archive_sha256:/ {
        print
        print "    | .publication += {wlan_pno_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    {print}
    END {if(source!=1 || stage!=1 || beacon!=1 || wrapper!=1 || receipt!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
