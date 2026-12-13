#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Append the MiPPS source and verification to the cumulative 7.3.8 build.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
name=uke-mipps-738
sources=$(realpath -e -- "$2")
archive=$sources/$name.tar.xz
[[ -d $sources && ! -e $3 && ! -L $3 && ! -e $archive && ! -L $archive ]]
scratch=$(mktemp -d)
trap 'find "$scratch" -depth -delete' EXIT
(
    cd "$repo/kernel/patches/power-supply/$name"
    sha256sum --quiet --strict -c SHA256SUMS
    mkdir "$scratch/$name"
    install -m644 SHA256SUMS "$scratch/$name/"
    while read -r hash file; do
        [[ $file =~ ^[a-zA-Z0-9_-]+\.(sha256|sh|patch|c)$ && ! -L $file ]]
        install -m644 -- "$file" "$scratch/$name/"
    done < SHA256SUMS
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$scratch" -cJf "$scratch/$name.tar.xz" "$name"
sha=$(sha256sum < "$scratch/$name.tar.xz" | cut -d ' ' -f 1)
awk -v sha="$sha" -v name="$name" '
    /^Source649:|uke-mipps-738/ {exit 1}
    /^Version:[[:space:]]+7\.3\.8$/ {version++}
    /^Source648: uke-pal-rust-738\.tar\.xz$/ {
        print; print "Source649: " name ".tar.xz"; source++; next
    }
    /^axion_layer=\$PWD\/native-generated\/uke-axion-memory-738$/ {
        print "mipps_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE649}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE649}\" -C \"$PWD/native-generated\""
        stage++
    }
    /bash "\$axion_layer\/with-axion.sh"/ {
        print "        bash \"$mipps_assets/with-mipps.sh\" \"$PWD\" --copr \\"
        wrapper++
    }
    /bash "\$camera_auto_flicker\/check-flicker-kernel-module.sh"/ {
        print "bash \"$mipps_assets/check-linked.sh\" \"%{_uke_out}\""
        check++
    }
    {print}
    END {if (version!=1 || source!=1 || stage!=1 || wrapper!=1 || check!=1) exit 1}
' "$1" > "$scratch/spec"
install -m644 "$scratch/$name.tar.xz" "$archive"
install -m644 "$scratch/spec" "$3"
