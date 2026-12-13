#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Render the supplemental RPM source against the cumulative 7.3.8 kernel recipe.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
name=uke-axion-memory-738
sources=$(realpath -e -- "$2")
[[ -d $sources && ! -e $3 && ! -L $3 && ! -e $sources/$name.tar.xz ]]
(cd "$repo/kernel/patches/boot/$name"; sha256sum --quiet --strict -c SHA256SUMS)
scratch=$(mktemp -d)
trap 'find "$scratch" -depth -delete' EXIT
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$repo/kernel/patches/boot" -cJf "$scratch/$name.tar.xz" "$name"
sha=$(sha256sum < "$scratch/$name.tar.xz" | cut -d ' ' -f 1)
awk -v sha="$sha" -v name="$name" '
    /^Source647:/ {exit 1}
    /^Source646: uke-keyboard-panel-738.tar.xz$/ {
        print; print "Source647: " name ".tar.xz"; source++; next
    }
    /^panel_layer=\$PWD\/native-generated\/uke-keyboard-panel-738$/ {
        print "axion_layer=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE647}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE647}\" -C \"$PWD/native-generated\""
        print "bash \"$axion_layer/stage.sh\" \"$unified_proof_assets\" \"$shared_senemos_producer\""
        print "bash \"$axion_layer/tests.sh\" \"$PWD\""
        stage++
    }
    /bash "\$panel_layer\/with-panel.sh"/ {
        print; print "        bash \"$axion_layer/with-axion.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /bash "\$camera_auto_flicker\/check-flicker-kernel-module.sh"/ {
        print "bash \"$unified_proof_assets/boot/image/prepare-android-device-mapper.sh\" --verify \"%{_uke_out}/.config\""
        print "test -s \"%{_uke_out}/fs/crypto/keyring.o\""
        print "test -s \"%{_uke_out}/mm/damon/reclaim.o\""
        print "test -s \"%{_uke_out}/mm/damon/lru_sort.o\""
        check++
    }
    /^grep -Fx .*CONFIG_ANDROID_BINDER_DEVICES=""[^ ]* %\{_uke_out\}\/\.config$/ {
        sub(/DEVICES=""/, "DEVICES=\"binder,hwbinder,vndbinder\"")
        binder++
    }
    {print}
    END { if (source!=1 || stage!=1 || wrapper!=1 || check!=1 || binder!=1) exit 1 }
' "$1" > "$scratch/spec"
rpm=$repo/packaging/rpm/kernel
bash "$rpm/sequence-axion-checks.sh" "$scratch/spec" "$scratch/ordered"
bash "$rpm/check-axion-sequence.sh" "$scratch/ordered"
install -m644 "$scratch/$name.tar.xz" "$sources/"
install -m644 "$scratch/ordered" "$3"
