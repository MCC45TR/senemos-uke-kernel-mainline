#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Extend the pinned 7.3.9-67 archive with the fitted FastRPC and USB layers.
set -euo pipefail
export LC_ALL=C
umask 022
[[ $# == 2 && -f $1 && ! -e $2 && ! -L $2 ]] || exit 2
patches=$(realpath -e "$(dirname "$0")/../../../kernel/patches")
input=$(realpath -e "$1")
output=$(realpath -m "$2")
tmp=$(mktemp -d "$(dirname "$output")/.uke-layers.XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
cp "$input" base.tar.xz
echo 'b84b74c8542b9835e26f81c35ccfd8fe893c255790f788fb39c65ece5c2b15fa  base.tar.xz' | sha256sum --strict --quiet -c -
tar -xJf base.tar.xz
cd layer
verify() {
    sha256sum --strict --quiet -c SHA256SUMS
    for f in */SHA256SUMS; do
        (cd "${f%/*}" && sha256sum --strict --quiet -c SHA256SUMS)
    done
}
verify
# Leave all previous files and modes intact except the declared layers.
for pair in algorithms:uke-ssc-fp-audio-739 usb:uke-audioreach-usb-739 eva:uke-eva-session-739; do
    name=${pair%:*}
    source=$patches/${pair#*:}
    (cd "$source" && sha256sum --strict --quiet -c SHA256SUMS)
    mkdir -p "$name"
    install -m644 "$source/SHA256SUMS" "$name/"
    while read -r hash file; do
        [[ $hash =~ ^[a-f0-9]{64}$ && $file =~ ^[a-z][a-z0-9.-]+$ ]]
        install -m644 "$source/$file" "$name/"
    done <"$source/SHA256SUMS"
    chmod 755 "$name"/{build-with-layer.sh,check.sh}
done
# APM/USB consumes the q6apm source produced by SPF.
sed -i 's|bash "$d/waydroid/build-with-layer.sh"|bash "$d/usb/build-with-layer.sh" "$PWD" "$d/usb" bash "$d/eva/build-with-layer.sh" "$PWD" "$d/eva" &|' apply.sh
[[ $(grep -Fc '"$d/spf" bash "$d/usb/build-with-layer.sh" "$PWD" "$d/usb" bash "$d/eva/build-with-layer.sh" "$PWD" "$d/eva" bash "$d/waydroid/build-with-layer.sh"' apply.sh) == 1 ]]
{
    awk '$2 != "apply.sh" && $2 != "algorithms/SHA256SUMS"' SHA256SUMS
    sha256sum apply.sh algorithms/SHA256SUMS usb/SHA256SUMS eva/SHA256SUMS
} | sort -k2 > updated
mv updated SHA256SUMS
bash -n apply.sh
verify
cd ..
tar --sort=name --mtime=@1797638400 --owner=0 --group=0 --numeric-owner -cJf out.tar.xz layer/
ln -T out.tar.xz "$output"
sha256sum "$output"
