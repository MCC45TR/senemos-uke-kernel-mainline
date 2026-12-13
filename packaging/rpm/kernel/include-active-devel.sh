#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Export the external-module tree before any temporary build layer unwinds.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
refresh=0
if [[ ${1:-} == --refresh ]]; then refresh=1; shift; fi
[[ $# == 3 ]] || { echo "Usage: $0 [--refresh] PARENT_SPEC SOURCES NEW_SPEC" >&2; exit 2; }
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
# The devel archive and the build-time check must use the same active UAPI.
runtime=$here/../../../kernel/patches/uke-oss-runtime-738
header=include/uapi/linux/qcom-camss-config.h
pin() { awk -v path="$header" '$2==path {print $1}' "$1"; }
before=$(pin "$runtime/before.sha256")
after=$(pin "$runtime/after.sha256")
[[ $before =~ ^[0-9a-f]{64}$ && $after =~ ^[0-9a-f]{64}$ ]]
[[ $(pin "$work/$name/headers.sha256") == "$after" ]]
if ((refresh)); then
    # An already ordered spec must retain the exact same runtime wrapper.
    [[ -f $sources/uke-oss-runtime-738.tar.xz ]]
    tar -xOJf "$sources/uke-oss-runtime-738.tar.xz" uke-oss-runtime-738/after.sha256 |
        cmp - "$runtime/after.sha256"
    runtime_sha=$(sha256sum <"$sources/uke-oss-runtime-738.tar.xz" |cut -d' ' -f1)
    [[ $(grep -Fc "$runtime_sha \"%{SOURCE655}\"" "$1") == 1 ]]
fi
awk -v refresh="$refresh" -v before="$before" -v after="$after" -v sha="$digest" '
    /"%\{_uke_devel\}\/include\/uapi\/linux\/qcom-camss-config[.]h" [|] sha256sum --check --strict$/ {
        if (sub(before, after) != 1 && !index($0, after)) exit 1
        camss++
    }
    /^Source614: uke-kernel-devel[.]tar[.]xz$/ { source++ }
    /"%\{SOURCE614\}" \| sha256sum -c --strict$/ {
        if (sub(/[a-f0-9]{64}/, sha) != 1) exit 1
        digest++
    }
    /\$uke_devel_assets\/build-with-devel[.]sh/ {
        if (refresh) {
            if (!axion || NR != axion + 1 || $0 !~ /%\{_uke_devel\} \\$/) exit 1
            moved++; print; next
        }
        if (devel || axion || $0 !~ /%\{_uke_devel\} \\$/) exit 1
        devel=$0
        next
    }
    /\$camera_auto_flicker\/build-flicker-kernel-layer[.]sh/ { camera++ }
    /\$mipps_assets\/with-mipps[.]sh/ { mipps++ }
    /\$oss_runtime_assets\/with-runtime[.]sh/ { oss++ }
    /\$axion_layer\/with-axion[.]sh/ {
        if (axion || (!refresh && !devel) || camera != 1 || mipps != 1 || oss != 1) exit 1
        print
        axion=NR
        if (refresh) next
        print devel
        moved++
        next
    }
    /^ +env UKE_CAMSS_MANAGER_REFERENCE=1 / {
        if (!axion || NR != axion + 1 + refresh) exit 1
        build++
    }
    /^bash native-generated\/uke-kernel-devel\/check[.]sh / { check++ }
    {print}
    END {
        if (camss!=1 || source!=1 || digest!=1 || moved!=1 || check!=1 || build!=1 ||
            camera!=1 || mipps!=1 || oss!=1) exit 1
    }
' "$1" >"$work/spec"
install -m644 "$work/$name.tar.xz" "$archive"
install -m644 "$work/spec" "$3"
