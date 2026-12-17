#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the exact Fedora-side reader on regular PC files only.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(dirname "$(realpath -e "$0")")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
sed -n '/^observe_misc(){/,/^}/p' "$here/android17-penguin-fedora-storage.sh" >reader
# shellcheck disable=SC1091
source ./reader
write_at(){ printf '%b' "$2" |dd of=fixture bs=1 seek="$1" conv=notrunc status=none; }
check(){
    local before result
    before=$(sha256sum fixture)
    result=$(observe_misc fixture)
    [[ $(sha256sum fixture) == "$before" ]]
    jq -e --arg command "$1" --argjson other "$2" --argjson idle "$3" '
        .=={command:$command,other_bcb_fields_nonzero:$other,merge_idle:$idle}' <<<"$result" >/dev/null
}
truncate -s 4M fixture
check empty false false
write_at 32768 '\x02\xb0\x0a\x74\x56\x00\x01'
check empty false true
write_at 0 'bootonce-bootloader\0'
check other false true
write_at 0 'boot-recovery\0'
check boot-recovery-with-tail false true
write_at 64 'recovery\n--private-argument\n'
check boot-recovery-with-tail true true
write_at 0 '\0'
check empty-with-tail true true
dd if=/dev/zero of=fixture bs=2048 count=1 conv=notrunc status=none
write_at 0 'boot-recovery'
check boot-recovery false true
write_at 13 'X'
check other false true
write_at 32774 '\x02'
check other false false
write_at 32774 '\x00'
write_at 32831 '\x01'
check other false false
# Change the first field between observations without relying on a race.
(
    # Called by the sourced observe_misc function.
    # shellcheck disable=SC2329
    od(){
        command od "$@"
        if [[ ! -f changed ]];then
            touch changed
            write_at 0 '\0'
        fi
    }
    if observe_misc fixture >rejected;then exit 1;fi
    [[ -f changed && ! -s rejected ]]
)
truncate -s 32831 fixture
if observe_misc fixture >rejected;then exit 1;fi
[[ ! -s rejected ]]
echo 'PASS recovery requests, command tails, private arguments, merge state and changed or short input'
