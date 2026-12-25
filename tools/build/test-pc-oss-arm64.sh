#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# PC-only checks on a reviewed source RPM and a prepared, reduced input tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $EUID != 0 && $4 =~ ^[0-9a-f]{64}$ ]]
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e "$1")
tree=$(realpath -e "$2")
srpm=$(realpath -e "$3")
sha=$4
[[ $(du -sk --apparent-size "$tree" |cut -f1) -lt 32768 ]]
[[ -z $(find "$tree" ! -type d ! -type f -print -quit) ]]
scratch=$(mktemp -d)
trap 'find "$scratch" -xdev -depth -delete' EXIT
df -Pk "$scratch" |awk 'NR==2 {exit $4<320*1024}'
cd "$scratch"
cp -R "$tree" inputs
hashes() ( cd inputs && find . -type f -print0 |sort -z |xargs -0 sha256sum; )
hashes >before
run() { bash "$here/pc-senemos.sh" "$parent" --test-oss-arm64 "$scratch/inputs" "$@"; }
run "$srpm" "$sha" --extended >result
grep -E '^Passed [0-9]+ ARM64 C runs,' result
[[ $(grep -c '^Verified uke-.* archive ' result) == 4 ]]
for token in 'PNO request' 'TWT:' 'FastRPC registration' 'FastRPC capability:' 'AudioReach:';do
    [[ $(grep -c "^$token" result) == 2 ]]
done
if grep -q '^FastRPC pages:' result;then
    [[ $(grep -c '^FastRPC pages: 1024 map, copy fault, unmap and retry cases passed$' result) == 2 ]]
fi
hashes |cmp - before
cases=0
refuse() {
    local expected=$1
    shift
    if run "$@" >failure 2>&1;then echo 'Unexpected replay success' >&2;exit 1;fi
    grep -Fq "$expected" failure
    ! grep -q '^Passed ' failure || exit 1
    ((++cases))
}
refuse 'Usage:' "$srpm" "$sha" --unknown
refuse 'Usage:' "$srpm" "$sha" --extended --extended
refuse 'Source RPM digest mismatch' "$srpm" "$(printf '%064d' 0)" --extended
if grep -q '^PASS WCN6750 IRQ rollback' result;then
    [[ $(grep -c '^PASS WCN6750 IRQ rollback' result) == 2 ]]
    f=drivers/net/wireless/ath/ath11k/ahb.c
    mv "inputs/$f" saved
    echo stale >"inputs/$f"
    refuse "$f: FAILED" "$srpm" "$sha" --extended
    mv saved "inputs/$f"
fi
if grep -q '^PASS ICE resume,' result;then
    [[ $(grep -c '^PASS ICE resume,' result) == 2 ]]
    f=drivers/soc/qcom/ice.c
    mv "inputs/$f" saved
    echo stale >"inputs/$f"
    refuse "$f: FAILED" "$srpm" "$sha" --extended
    mv saved "inputs/$f"
fi
for f in drivers/net/wireless/ath/ath11k/wow.c drivers/misc/fastrpc.c \
         sound/soc/qcom/qdsp6/audioreach.{c,h} include/uapi/sound/compress_params.h;do
    mv "inputs/$f" saved
    echo stale >"inputs/$f"
    refuse "$f: FAILED" "$srpm" "$sha" --extended
    mv saved "inputs/$f"
done
if grep -q '^8192 service cases,' result;then
    [[ $(grep -c '^8192 service cases,' result) == 2 ]]
    f=drivers/power/supply/qcom_battmgr_uke_control.h
    mv "inputs/$f" saved
    echo stale >"inputs/$f"
    refuse "$f: FAILED" "$srpm" "$sha" --extended
    mv saved "inputs/$f"
fi
hashes |cmp - before
echo "PASS four OSS archives, paired host and ARM64 results, $cases refusals and unchanged inputs"
