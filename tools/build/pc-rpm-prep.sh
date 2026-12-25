#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Runs inside the disposable RPM worker. Only the prep shell is wrapped.
set -Eeuo pipefail
[[ $# == 1 && -f $1 ]]
script=$(realpath -e "$1")
base=$(dirname "$(realpath -e "$0")")
tree=linux-7.3.5
version=7.3.8
if [[ -f $base/evr ]]; then
    evr=$(<"$base/evr")
    [[ $evr =~ ^7[.]3[.][89]-[1-9][0-9]*[.]fc46$ ]]
    version=${evr%%-*}
fi
dir=$base/build/BUILD/senemos-uke-linux-kernel-mainline-unstable-$version-build
if [[ -f $base/build/SPECS/senemos-uke-linux-kernel-mainline-dev.spec ]]; then
    dir=$base/build/BUILD/senemos-uke-linux-kernel-mainline-dev-$version-build
fi
shell=$BASH
# Bind the stored tree to the exact RPM-expanded prep commands. Always
# execute the signed upstream source check and regenerate its receipts.
if [[ $(grep -c '^uke_prep_start=\$SECONDS$' "$script") != 1 ||
      $(grep -c '^grep -F "\[GNUPG:\] VALIDSIG ' "$script") != 1 ||
      ! -d $dir || -e $dir/$tree || -L $dir/$tree ]]; then
    exec "$shell" -e "$script"
fi
sed -n '/^uke_prep_start=\$SECONDS$/,$p' "$script" |sha256sum >"$base/prep.commands"
archive=$base/prep.previous
if [[ -f $archive && -f $base/prep.digest &&
      $(sha256sum <"$archive" |cut -d' ' -f1) == "$(<"$base/prep.digest")" ]] &&
   zstd -qdc "$archive" |tar -xf - -O prep.commands |cmp - "$base/prep.commands"; then
    sed '/^grep -F "\[GNUPG:\] VALIDSIG /q' "$script" >"$base/prep.verify"
    "$shell" -e "$base/prep.verify"
    zstd -qdc "$archive" |tar -xf - -C "$dir" "$tree"
    [[ -d $dir/$tree && ! -L $dir/$tree ]]
    touch "$base/prep.restored"
    echo "UKE_BUILD_STAGE source_prepare cache=hit"
    exit 0
fi
echo "UKE_BUILD_STAGE source_prepare cache=miss"
"$shell" -e "$script"
if [[ -f $base/prep.allow && -d $dir/$tree && ! -L $dir/$tree ]]; then
    if ( ulimit -f 786432
         tar -C "$base" -cf - prep.commands -C "$dir" "$tree" |
             zstd -q -T4 -1 -o "$base/prep.pending" ); then
        mv -T "$base/prep.pending" "$base/prep.ready"
    else
        rm -f "$base/prep.pending"
        echo 'Could not retain prepared tree, continuing build' >&2
    fi
fi
