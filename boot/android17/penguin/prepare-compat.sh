#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build host only. Export selected userspace headers and Wi-Fi Display ABI.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 ]] || { echo "Usage: $0 SENEMOS_LINUX PINEAPPLE_MODULES LINEAGE_COMPAT NEW_DIRECTORY" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
linux=$(realpath -e "$1")
modules=$(realpath -e "$2")
compat=$(realpath -e "$3")
dest=$(realpath -e "$(dirname "$4")")/$(basename "$4")
[[ ! -e $dest && ! -L $dest ]]
work=$(mktemp -d "$(dirname "$dest")/.uke-compat.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir -p scripts export/input-compat
cp "$linux"/scripts/{headers_install.sh,unifdef.c} scripts/
sha256sum --strict --quiet -c - <<'SUM'
bbd99d01cd3149ff0e23c6b0cc84f4d58620fb40a8e6b27fb5dd907a039a524d  scripts/headers_install.sh
3d3523b648e4f8a76d443e8b3e0bc9b1a286a24736dc12c21c6d8379ff265dde  scripts/unifdef.c
SUM
gcc -O2 -o scripts/unifdef scripts/unifdef.c
rev=ab7f2bf99a6fd0c33a675924088935018c8492d5
git -C "$modules" archive "$rev" qcom/opensource/{audio-kernel,display-drivers}/include/uapi | tar xf -
for kind in display audio;do
    out=export/$kind-uapi
    mkdir -p "$out/include"
    cp "$here/$kind.bp.in" "$out/Android.bp"
    while read -r digest rel; do
        [[ $rel =~ ^[a-z0-9_/.-]+\.h$ && $rel != *..* ]]
        src=display-drivers/include/uapi
        if [[ $kind == audio ]];then src=audio-kernel/include/uapi/audio;fi
        mkdir -p "$out/include/$(dirname "$rel")"
        scripts/headers_install.sh "qcom/opensource/$src/$rel" "$out/include/$rel"
    done < "$here/$kind.sha256"
    (cd "$out/include"; sha256sum --strict --quiet -c "$here/$kind.sha256")
done
rev=f94b92825fe40b51ad03cc000abea3405ed148f4
git -C "$compat" archive "$rev" libinput | tar xf - -C export/input-compat
git -C "$compat" show "$rev:libaudioclient/AudioTrack.cpp" >export/input-compat/AudioTrack.cpp
for ext in cpp h;do
    git -C "$compat" show "$rev:libgui/SurfaceComposerClient.$ext" >"export/input-compat/SurfaceComposerClient.$ext"
done
git -C "$compat" show "$rev:Android.bp" | sed -n '1,6p;404,420p' >export/input-compat/Android.bp
(cd export/input-compat; sha256sum --strict --quiet -c "$here/input.sha256")
mv -Tn export "$dest"
[[ ! -e export ]]
