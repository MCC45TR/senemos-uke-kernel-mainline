#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Add the FS19xx reader and isolated packet check to the cumulative kernel build.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
name=uke-pal-rust-738
sources=$(realpath -e -- "$2")
archive=$sources/$name.tar.xz
[[ -d $sources && ! -e $3 && ! -L $3 && ! -e $archive && ! -L $archive ]]
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
(
    cd "$repo/kernel/patches/sound/$name"
    sha256sum --quiet --strict -c SHA256SUMS
    mkdir "$scratch/$name"
    install -m644 SHA256SUMS "$scratch/$name/"
    while read -r hash file; do
        [[ $file =~ ^[a-zA-Z0-9_-]+\.(rs|sha256|sh|patch|c)$ && ! -L $file ]]
        install -m644 -- "$file" "$scratch/$name/"
    done < SHA256SUMS
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$scratch" -cJf "$scratch/$name.tar.xz" "$name"
sha=$(sha256sum < "$scratch/$name.tar.xz" | cut -d ' ' -f 1)
awk -v sha="$sha" -v name="$name" '
    /^Source648:|uke-pal-rust-738/ {exit 1}
    /^Source647: uke-axion-memory-738\.tar\.xz$/ {
        print; print "Source648: " name ".tar.xz"; source++; next
    }
    /^axion_layer=\$PWD\/native-generated\/uke-axion-memory-738$/ {
        print "pal_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE648}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE648}\" -C \"$PWD/native-generated\""
        stage++
    }
    /bash "\$axion_layer\/with-axion.sh"/ {
        print "        bash \"$pal_assets/with-pal.sh\" \"$PWD\" \"$pal_assets\" --copr \\"
        wrapper++
    }
    /bash "\$camera_auto_flicker\/check-flicker-kernel-module.sh"/ {
        print "bash \"$pal_assets/check-linked.sh\" \"%{_uke_out}\""
        check++
    }
    {print}
    END {if (source!=1 || stage!=1 || wrapper!=1 || check!=1) exit 1}
' "$1" > "$scratch/spec"
install -m644 "$scratch/$name.tar.xz" "$archive"
install -m644 "$scratch/spec" "$3"
