#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Use the approved five-image build and a matching signed child.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 ]] || { echo "Usage: $0 PRODUCT VENDOR_PIN INPUTS INPUT_PIN" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
product=$(realpath -e "$1")
inputs=$(realpath -e "$3")
tool=$repo/boot/android17/penguin/shared-logical.sh
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
reject(){
    if bash "$tool" --check-product "$@" >log 2>&1;then
        echo "Accepted inconsistent PenguinOS input" >&2
        exit 1
    fi
}
bad=$(printf '%064d' 0)
reject "$product" "$bad" "$inputs" "$4"
reject "$product" "$2" "$inputs" "$bad"
mkdir changed
cp "$inputs"/{init,fstab.qcom,vbmeta_system.img,SHA256SUMS} changed/
chmod u+w changed/vbmeta_system.img
printf X >>changed/vbmeta_system.img
reject "$product" "$2" changed "$4"
bash "$tool" --check-product "$product" "$2" "$inputs" "$4"
echo 'PASS logical image checks and mismatched receipt and child controls'
