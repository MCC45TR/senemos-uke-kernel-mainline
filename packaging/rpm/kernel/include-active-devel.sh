#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Export the external-module tree before any temporary build layer unwinds.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
here=$(dirname "$(realpath -e -- "$0")")
sources=$(realpath -e -- "$2")
name=uke-kernel-devel
archive=$sources/$name.tar.xz
[[ -f $1 && -d $sources && ! -e $3 && ! -L $3 && ! -e $archive && ! -L $archive ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/$name"
install -m644 "$here"/devel/{README.md,build-with-devel.sh,check.sh,headers.sha256,prepare-host.sh} "$work/$name/"
tar -C "$work" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 \
    --mode='u+rwX,go+rX,go-w' -cJf "$work/$name.tar.xz" "$name"
digest=$(sha256sum <"$work/$name.tar.xz" |cut -d' ' -f1)
awk -v sha="$digest" '
    /^Source614: uke-kernel-devel[.]tar[.]xz$/ { source++ }
    /"%\{SOURCE614\}" \| sha256sum -c --strict$/ {
        if (sub(/[a-f0-9]{64}/, sha) != 1) exit 1
        digest++
    }
    /\$uke_devel_assets\/build-with-devel[.]sh/ {
        if (devel || axion || $0 !~ /%\{_uke_devel\} \\$/) exit 1
        devel=$0
        next
    }
    /\$camera_auto_flicker\/build-flicker-kernel-layer[.]sh/ { camera++ }
    /\$mipps_assets\/with-mipps[.]sh/ { mipps++ }
    /\$oss_runtime_assets\/with-runtime[.]sh/ { oss++ }
    /\$axion_layer\/with-axion[.]sh/ {
        if (!devel || camera != 1 || mipps != 1 || oss != 1) exit 1
        print
        print devel
        axion=NR
        moved++
        next
    }
    /^ +env UKE_CAMSS_MANAGER_REFERENCE=1 / {
        if (!axion || NR != axion + 1) exit 1
        build++
    }
    /^bash native-generated\/uke-kernel-devel\/check[.]sh / { check++ }
    {print}
    END {
        if (source!=1 || digest!=1 || moved!=1 || check!=1 || build!=1 ||
            camera!=1 || mipps!=1 || oss!=1) exit 1
    }
' "$1" >"$work/spec"
install -m644 "$work/$name.tar.xz" "$archive"
install -m644 "$work/spec" "$3"
