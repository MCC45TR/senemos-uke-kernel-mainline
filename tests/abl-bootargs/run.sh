#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Host contract for the ABL transform and selector. Inputs are DT blobs and
# the host build of uke_abl_transform used by the ABL device-tree tests.
set -Eeuo pipefail
umask 077
export LC_ALL=C

if [[ $# != 6 || ! -x $1 || ! -s $2 || ! -s $3 || ! -s $4 || ! -r $5 || ${5##*/} != uke-root-selector.h ]]; then
    printf 'Usage: %s HOST_TRANSFORM INPUT_DTB UFS_DTBO USB_DTBO SELECTOR_HEADER NEW_OUTPUT_DIRECTORY\n' "$0" >&2
    exit 64
fi

transform=$(realpath -e "$1")
input=$(realpath -e "$2")
ufs=$(realpath -e "$3")
usb=$(realpath -e "$4")
selector=$(realpath -e "$5")
mkdir -- "$6"
cd -- "$6"
sha256sum -- "$input" "$ufs" "$usb" "$selector" > inputs.sha256

cat > select-root.c <<'C'
#include <stdio.h>
#include <string.h>
#define UKE_INIT
#include "uke-root-selector.h"

int main(int argc, char **argv)
{
    static const char initial[] =
        "root=PARTLABEL=linux rw rootfstype=ext4,f2fs,xfs,btrfs panic=0";
    char line[2048];
    if (argc != 2)
        return 64;
    memcpy(line, initial, sizeof(initial));
    int selected = uke_select_root(line, sizeof(line), argv[1], strlen(argv[1]) + 1);
    if (selected < 0)
        return strcmp(line, initial) == 0 ? 65 : 70;
    puts(line);
    return 0;
}
C
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -I "${selector%/*}" select-root.c -o select-root

check() {
    local name=$1 handoff=$2 expected=$3 observed status=0
    cp -- "$input" "$name.input.dtb"
    fdtput -t s "$name.input.dtb" /chosen bootargs "$handoff"
    "$transform" "$name.input.dtb" "$ufs" "$usb" "$name.transformed.dtb" > "$name.transform.log"
    observed=$(fdtget -t s "$name.transformed.dtb" /chosen bootargs)
    [[ $observed == "$handoff" ]]
    ./select-root "$observed" > "$name.effective" || status=$?
    if [[ $expected == rejected ]]; then
        [[ $status == 65 && ! -s $name.effective ]]
    else
        [[ $status == 0 && $(<"$name.effective") == "$expected" ]]
    fi
    printf '%s\t%s\n' "$name" "$expected"
}

userdata='root=PARTLABEL=userdata rw rootfstype=ext4,f2fs,xfs,btrfs panic=10'
check slot-a 'senemos.root=userdata androidboot.slot_suffix=_a' "$userdata androidboot.slot_suffix=_a"
check slot-b 'androidboot.slot_suffix=_b senemos.root=userdata' "$userdata androidboot.slot_suffix=_b"
check linux-default '' 'root=PARTLABEL=linux rw rootfstype=ext4 panic=0'
check duplicate-root 'senemos.root=userdata senemos.root=linux androidboot.slot_suffix=_b' rejected
check duplicate-slot 'senemos.root=userdata androidboot.slot_suffix=_a androidboot.slot_suffix=_b' rejected
check invalid-slot 'senemos.root=userdata androidboot.slot_suffix=_c' rejected
sha256sum --check --strict --status inputs.sha256
