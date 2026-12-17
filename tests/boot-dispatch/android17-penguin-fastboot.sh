#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Rehearse a standalone ZIP64 with the PC fastboot client on isolated loopback.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $EUID != 0 && $2 =~ ^[a-f0-9]{64}$ && $4 =~ ^[ab]$ ]] || {
    echo "Usage: $0 FACTORY_ZIP ZIP_SHA256 GEOMETRY SLOT" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
zip=$(realpath -e "$1")
geometry=$(realpath -e "$3")
[[ -f $zip && $(sha256sum <"$zip" |cut -d' ' -f1) == "$2" ]]
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
[[ $(df -B1 --output=avail .|tail -1) -gt 16106127360 ]]
jq -er 'select(.product=="uke" and .partitions.super==11274289152) |
    .partitions | to_entries[] | [.key,.value] | @tsv' "$geometry" >sizes
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/android17-penguin-fastboot.cpp" -o fixture
# No access to the host network, USB, user configuration or block devices.
# Host-backed private scratch accommodates the expanded files on small PCs.
mkdir scratch
run(){
    timeout 180 bwrap --unshare-all --die-with-parent --cap-drop ALL \
        --ro-bind /usr /usr --symlink usr/lib64 /lib64 --symlink usr/lib /lib \
        --dev /dev --proc /proc --bind "$work/scratch" /tmp --chdir /tmp \
        --ro-bind "$zip" /factory.zip --ro-bind "$work/fixture" /fixture \
        --ro-bind "$work/sizes" /sizes --clearenv --setenv HOME /tmp \
        --setenv PATH /usr/bin /fixture "$@" >trial.log 2>&1 || {
            tail -24 trial.log >&2
            exit 1
        }
}
other=a
if [[ $4 == a ]];then other=b;fi
for pair in 'product wrong' 'slot-count 1' 'unlocked no' 'is-userspace yes' \
    'snapshot-update-status merging' 'partition-size:super 0x40000000' \
    "partition-size:boot_$4 0x4000000" "current-slot $other";do
    run "$4" "${pair% *}" "${pair##* }"
    echo "PASS rejected $pair before any write"
done
run "$4"
tail -1 trial.log
