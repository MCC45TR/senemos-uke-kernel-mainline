#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the ARM64 scan path even when Clang inlines the frame reader.
set -euo pipefail
export LC_ALL=C
[[ $# == 3 && $3 =~ ^7[.]3[.]9-[1-9][0-9]*-unstable$ ]]
check=$(realpath -e "$1")
out=$(realpath -e "$2")
module=$out/drivers/input/touchscreen/nt36532-uke/nt36532-uke-touch.ko
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
readelf -Ws "$module" >"$tmp/sym"
readelf -SW "$module" >"$tmp/sections"
readelf -rW "$module" >"$tmp/rel"
section=$(sed -nE 's/^ *\[ *([0-9]+)\] +\.text +PROGBITS .*/\1/p' "$tmp/sections")
[[ $section =~ ^[0-9]+$ ]]
reader=nvt_read_contacts
if ! awk '$4=="FUNC" && $7!="UND" && $8=="nvt_read_contacts" {found=1} END {exit !found}' "$tmp/sym";then
    reader=nvt_scan_contacts
fi
# Both initial and retry paths must call the actual decoder and watchdog
# from this function's range in .text. Unrelated callers cannot qualify.
awk -v section="$section" -v reader="$reader" '
    NR==FNR {
        if ($4=="FUNC" && $7==section && $8==reader) {
            entries++
            start=strtonum("0x"$2)
            end=start+$3
        }
        next
    }
    /^Relocation section / { text=($3=="\047.rela.text\047"); next }
    text && $3=="R_AARCH64_CALL26" {
        at=strtonum("0x"$1)
        if (start<=at && at<end) {
            if ($5=="nvt_uke_watchdog") calls=calls "W"
            if ($5=="nvt_uke_decode") calls=calls "D"
        }
    }
    END {exit !(entries==1 && calls=="WDWD")}
' "$tmp/sym" "$tmp/rel"
if [[ $reader == nvt_scan_contacts ]];then
    [[ $(grep -Fc '"nvt_read_contacts"' "$check") == 1 ]]
    sed 's/"nvt_read_contacts"/"nvt_scan_contacts"/' "$check" >"$tmp/linked"
    sed 's/"nvt_scan_contacts"/"nvt_read_contacts"/' "$tmp/linked" | cmp - "$check"
    check=$tmp/linked
fi
bash "$check" linked "$out" "$3"
