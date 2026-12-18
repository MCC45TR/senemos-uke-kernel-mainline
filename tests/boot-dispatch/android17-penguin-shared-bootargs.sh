#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise the prepared ARM64 selector and host dispatcher together.
# No DT transform or device boot. Never feed the computed cmdline to a VM.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && $(uname -m) == x86_64 && $# == 5 && $3 =~ ^[ab]$ ]] || {
    echo "Usage: $0 PREPARED_LINUX SHARED_KERNEL SLOT SIGNED_DIR FIXTURE_DISPATCHER" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
# shellcheck disable=SC1091
source "$here/../../boot/image/avb-structure.sh"
linux=$(realpath -e "$1")
kernel=$(realpath -e "$2")
signed=$(realpath -e "$4")
dispatcher=$(realpath -e "$5")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(cd "$signed";sha256sum --strict --quiet -c SHA256SUMS)
grep -Fxq "slot=$3" "$signed/request.txt"
"$linux/scripts/extract-ikconfig" "$kernel" >config
grep -Fxq CONFIG_CMDLINE_FORCE=y config
initial=$(sed -n 's/^CONFIG_CMDLINE="\([^"]*\)"$/\1/p' config)
[[ $initial == *'senemos.boot=shared-v1'* && $initial != *$'\n'* ]]
cat >select.c <<'C'
#include <stdio.h>
#include <string.h>
#include "setup.h"
#define UKE_INIT
#include "uke-super-root-selector.h"

int main(int argc, char **argv)
{
    char cmdline[COMMAND_LINE_SIZE];
    if (argc != 3 || strlen(argv[1]) >= sizeof(cmdline))
        return 2;
    strcpy(cmdline, argv[1]);
    if (uke_select_root(cmdline, sizeof(cmdline), argv[2], strlen(argv[2]) + 1) < 0)
        return 1;
    return puts(cmdline) < 0;
}
C
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -I "$linux/arch/arm64/kernel" \
    -I "$linux/arch/arm64/include/uapi/asm" select.c -o select
images=("$signed/vbmeta.img" "$signed/vbmeta_system.img")
uke_avb_structure "${images[0]}" >handoff
uke_avb_structure "${images[1]}" >>handoff
size=$(stat -c%s handoff)
digest=$(sha256sum <handoff|cut -d' ' -f1)
slot=androidboot.slot_suffix=_$3
avb="androidboot.vbmeta.hash_alg=sha256 androidboot.vbmeta.size=$size androidboot.vbmeta.digest=$digest"
# The AVB tuple may arrive in chosen/bootargs, bootconfig, or both.
printf 'androidboot.vbmeta.hash_alg = "sha256"\nandroidboot.vbmeta.size = "%s"\nandroidboot.vbmeta.digest = "%s"\n' \
    "$size" "$digest" >properties
: >empty
verify(){
    "$dispatcher" --check-shared-handoff-fixture "$(<cmdline)" &&
        "$dispatcher" --check-android-avb-handoff "${images[@]}" cmdline "$1"
}
for mode in chosen bootconfig both;do
    input="senemos.root=linux $slot"
    config=properties
    if [[ $mode != bootconfig ]];then input+=" $avb";fi
    if [[ $mode == chosen ]];then config=empty;fi
    ./select "$initial" "$input" >cmdline
    grep -Fq " $slot " cmdline
    grep -Fq ' rootfstype=ext4 ' cmdline
    verify "$config"
done
reject(){
    if verify "$1" >error 2>&1;then echo 'Unexpected handoff acceptance' >&2;exit 1;fi
    grep -Fq "$2" error || { cat error >&2;exit 1; }
}
sed 's/size = .*/size = "1"/' properties >stale
reject stale 'conflicting'
./select "$initial" "senemos.root=linux $slot" >cmdline
reject empty 'missing or unsupported'
reject stale 'vbmeta differs'
for invalid in "senemos.root=userdata $slot" "$slot $avb $avb";do
    ./select "$initial" "$invalid" >cmdline
    reject properties 'did not admit'
done
if ./select "$initial" "$slot $slot" >cmdline;then exit 1;fi
echo "PASS host shared slot $3 selector, three AVB delivery modes and six rejected inputs"
