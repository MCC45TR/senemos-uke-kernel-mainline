#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC verifier for the exact signed AVB pair used by the factory and VM tools.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 ]] || {
    echo "Usage: $0 SIGNED_DIR SIGNED_PIN ROOT_PIN SLOT GEOMETRY RECOVERY_PREFIX" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
pg=$here/../../boot/android17/penguin
source "$pg/factory-chain.sh"
inputs=$(realpath -e "$1")
geometry=$(realpath -e "$5")
recovery=$(realpath -e "$6")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
penguin_factory_chain "$inputs" "$2" "$3" "$4" "$geometry" "$recovery"
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/android17-penguin-version.cpp" -lcrypto -o check
./check vbmeta.img
for img in vbmeta.img vbmeta_system.img;do
    uke_avb_structure "$img" >unpadded
    uke_avb_structure unpadded |cmp - unpadded
    cat unpadded >>handoff
    cp unpadded bad
    printf X >>bad
    if uke_avb_structure bad >/dev/null;then exit 1;fi
    head -c -1 unpadded >bad
    if uke_avb_structure bad >/dev/null;then exit 1;fi
done
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
[[ $(avbtool calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256) == "$(digest handoff)" ]]
mkdir changed replay
cp request.txt vbmeta.img vbmeta_system.img changed/
refuse(){
    # A separate shell preserves errexit inside the verifier on failures.
    if (cd replay && bash -Eeuo pipefail -c 'source "$1";shift;penguin_factory_chain "$@"' \
        test "$pg/factory-chain.sh" "$work/changed" "$1" "$2" "$3" "$geometry" "$recovery") >error 2>&1;then
        echo 'Invalid AVB pair accepted' >&2
        exit 1
    fi
}
other=a
if [[ $4 == a ]];then other=b;fi
refuse "$2" "$3" "$other"
refuse "$2" "$(printf '%064d' 0)" "$4"
# Alter a signature byte deterministically and issue a fresh outer digest.
# This must fail independently of the caller's receipt check.
byte=$(od -An -tu1 -j288 -N1 changed/vbmeta.img)
printf '%b' "\\$(printf '%03o' "$((byte^1))")" |dd of=changed/vbmeta.img bs=1 seek=288 conv=notrunc status=none
(cd changed;sha256sum request.txt vbmeta.img vbmeta_system.img) >changed.sha256
refuse "$(digest changed.sha256)" "$3" "$4"
echo "PASS signed factory chain, $(stat -c%s handoff) unpadded bytes, slot, key, length and signature controls"
