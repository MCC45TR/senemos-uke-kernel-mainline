#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
patch=../../kernel/patches/net/wireless/ath11k/uke-wlan-pno-738/0001-ath11k-track-network-detection-per-interface.patch
{
    echo 'NIC statistics:'
    echo '   unrelated: 999'
    sed -n 's/^+.*= "\(twt_fw_[a-z_]*\)",$/   \1: 0/p' "$patch"
} >"$work/raw"
printf 'uke-twt-v1 %064d 7.3.8-36-unstable 7 10.00\n' 1 >"$work/a"
bash twt.sh parse < "$work/raw" >>"$work/a"
[[ $(wc -l < "$work/a") == 14 ]]
sed '1s/10.00/12.00/;s/enable_ok: 0/enable_ok: 9/;s/add_ok: 0/add_ok: 1/' "$work/a" >"$work/b"
bash twt.sh compare "$work/a" "$work/b" >"$work/log"
grep -Fxq 'twt_fw_add_ok: 1' "$work/log"
grep -Fxq 'twt_fw_enable_ok: 9' "$work/log"
cases=0
for change in '1s/0001/0002/' '1s/-36-/-35-/' '1s/ 7 / 5 /' '1s/12.00/10.00/' \
    '2d' '3p' '3s/0/-1/' '4s/0/01/' '5s/0/1e7/' '2s/9/9007199254740992/' \
    '5s/_other/_bad/' '6s/1/1 2/' '14s/0/1/'; do
    sed "$change" "$work/b" >"$work/fault"
    if bash twt.sh compare "$work/a" "$work/fault" >"$work/log"; then exit 1; fi
    ((++cases))
done
sed '1s/10.00/13.00/' "$work/a" >"$work/backwards"
if bash twt.sh compare "$work/b" "$work/backwards" >/dev/null; then exit 1; fi
echo "PASS TWT capture filtering, deltas and $((cases+1)) refusals"
