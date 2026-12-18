#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Negative controls for a retained one-slot shared super. No physical device access.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $1 =~ ^[ab]$ ]]
selected=$1
other=b
if [[ $selected == b ]];then other=a;fi
check=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin/shared-layout.sh")
super=$(realpath -e "$2")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
manifest=$super/shared-super.json
layout=$super/layout.txt
logical=$super/logical.sha256
jq -e --arg empty "$other" '.schema_version==2 and .empty_slot==$empty' "$manifest" >/dev/null
bash "$check" "$manifest" "$layout" "$logical" "$selected"
reject(){
    if bash "$check" "$@";then echo 'Invalid shared layout accepted' >&2;exit 1;fi
}
reject "$manifest" "$layout" "$logical" "$other"
for filter in '.schema_version=1' 'del(.empty_slot)' '.empty_slot=.slots[0].slot' \
    '.tail_bytes+=4096' '.slots[0].logical_bytes-=4096' '.slots+=.slots' '.flash_targets=["super"]';do
    jq "$filter" "$manifest" >bad.json
    reject bad.json "$layout" "$logical" "$selected"
done
sed "s/^  Name: vendor_$other$/  Name: vendor_$selected/" "$layout" >bad
reject "$manifest" bad "$logical" "$selected"
sed "/^  Name: vendor_$other$/a\\    0 .. 7 linear super 2048" "$layout" >bad
reject "$manifest" bad "$logical" "$selected"
sed '0,/^super: 2048 /s//super: 4096 /' "$layout" >bad
reject "$manifest" bad "$logical" "$selected"
sed '0,/Attributes: readonly/s//Attributes: none/' "$layout" >bad
reject "$manifest" bad "$logical" "$selected"
sed "s/_${selected}[.]img$/_${other}.img/" "$logical" >bad
reject "$manifest" "$layout" bad "$selected"
head -n -1 "$logical" >bad
reject "$manifest" "$layout" bad "$selected"
echo "PASS shared $selected layout, empty $other, malformed declarations, extents and logical digest names"
