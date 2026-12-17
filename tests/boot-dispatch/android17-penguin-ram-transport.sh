#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline RAM transport. No access to device nodes or the host network.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 2 && $2 =~ ^[a-f0-9]{64}$ && $EUID != 0 ]] || {
    echo "Usage: $0 RAM_IMAGE SHA256" >&2;exit 2
}
here=$(dirname "$(realpath -e "$0")")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
[[ -f $1 && $(stat -c%s "$1") -lt 100663296 ]]
cp --reflink=auto "$1" "$work/ram.img"
cd "$work"
echo "$2  ram.img" |sha256sum --strict --quiet -c -
[[ $(head -c8 ram.img) == ANDROID! ]]
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/android17-penguin-fastboot.cpp" -o fixture
exercise(){
    timeout -k 2 30 bwrap --unshare-all --die-with-parent --cap-drop ALL \
        --ro-bind /usr /usr --symlink usr/lib64 /lib64 --symlink usr/lib /lib \
        --dev /dev --proc /proc --tmpfs /tmp --chdir /tmp \
        --ro-bind "$work/ram.img" /ram.img --ro-bind "$work/$2" /expected.img \
        --ro-bind "$work/fixture" /fixture --clearenv --setenv HOME /tmp \
        --setenv PATH /usr/bin /fixture "$1" >result 2>&1
}
for mode in --ram --ram-disconnect;do
    exercise "$mode" ram.img || { tail -12 result >&2;exit 1; }
    tail -1 result
done
cp --reflink=auto ram.img changed
printf X |dd of=changed bs=1 seek=0 conv=notrunc status=none
if exercise --ram changed;then exit 1;fi
grep -Eq '(^|[[:space:]])RAM payload differs$' result
echo 'PASS byte mismatch rejected before boot'
