#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise the prepared ARM64 selector and host dispatcher together.
# Optional offline DT replay. Never feed the computed cmdline to a VM.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && $(uname -m) == x86_64 &&
    ( $# == 5 || ( $# == 9 && $6 == --board ) ) && $3 =~ ^[ab]$ ]] || {
    echo "Usage: $0 PREPARED_LINUX SHARED_KERNEL SLOT SIGNED_DIR FIXTURE_DISPATCHER [--board V4 LIVE LIVE_SHA256]" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
# shellcheck disable=SC1091
source "$here/../../boot/image/avb-structure.sh"
linux=$(realpath -e "$1")
kernel=$(realpath -e "$2")
signed=$(realpath -e "$4")
dispatcher=$(realpath -e "$5")
if (( $# == 9 ));then
    ulimit -c 0
    v4=$(realpath -e "$7")
    live=$(realpath -e "$8")
    [[ -f $8 && ! -L $8 && -O $8 && $(stat -c%a "$8") =~ ^[46]00$ &&
        $(stat -c%s "$8") -le 1048576 && $9 =~ ^[0-9a-f]{64}$ ]]
fi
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
if (( $# == 9 ));then
    cp "$live" measurement
    echo "$9  measurement" |sha256sum --strict --quiet -c -
    for file in boot.img vendor_boot.img dtbo.img;do
        cp --reflink=auto "$v4/$file" .
        grep -Fxq "$(sha256sum "$file")" "$signed/request.txt"
    done
    unpack_bootimg --boot_img boot.img --out boot >boot.info
    unpack_bootimg --boot_img vendor_boot.img --out vendor >vendor.info
    cmp boot/kernel "$kernel"
    # Only the reviewed Uke DTB set and single-entry DTBO table. A new
    # board pairing requires an independent review before extending this.
    word(){ od -An -N4 -j "$2" -v -tu4 --endian=big "$1" |tr -d ' '; }
    offset=0
    for index in 0 1 2 3;do
        [[ $(word vendor/dtb "$offset") == 3490578157 ]]
        length=$(word vendor/dtb "$((offset+4))")
        (( length>=40 && length<2097152 ))
        if (( index==2 ));then
            dd if=vendor/dtb of=base.dtb bs=1M skip="$offset" count="$length" iflag=skip_bytes,count_bytes status=none
        fi
        offset=$((offset+length))
    done
    [[ $(stat -c%s vendor/dtb) == "$offset" ]]
    table='d7b7ab1e 00090791 00000020 00000020 00000001 00000020 00001000 00000000'
    [[ $(od -An -tx4 --endian=big -N32 dtbo.img |xargs) == "$table" &&
        $(word dtbo.img 32) == 591697 && $(word dtbo.img 36) == 64 ]]
    dd if=dtbo.img of=board.dtbo bs=1M skip=64 count=591697 iflag=skip_bytes,count_bytes status=none
    sha256sum --strict --quiet -c - <<'SUM'
288246381e84b974f7e272c3ec7dda764822d8b22b261a9964533342dd255df5  base.dtb
f6e2bb9f5bb4a93f4513552412b902b761f3295900b35ac953aeb9af7b2848eb  board.dtbo
SUM
    mkdir linux asm generated
    ln -s "$linux/include/dt-bindings" .
    for header in linux/{cache,init,kernel,libfdt,sizes,elfnote,bootconfig,of,string} asm/{memory,processor,setup};do
        : >"$header.h"
    done
    cp "$linux/include/linux/kconfig.h" linux/
    awk -F= '/^CONFIG_[A-Z0-9_]+=y$/ {print "#define " $1 " 1"}
             /^CONFIG_[A-Z0-9_]+=m$/ {print "#define " $1 "_MODULE 1"}' config >generated/autoconf.h
    lib=$linux/scripts/dtc/libfdt
    "${CC:-cc}" -O2 -std=gnu11 -Wall -Werror -I. -I"$linux/arch/arm64/kernel" -I"$lib" \
        -I"$linux/arch/arm64/include/uapi/asm" "$here/penguin-abl.c" "$lib/"*.c -o replay
fi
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
    # Both uses the same chosen input as chosen. Only the bootconfig differs.
    if (( $# == 9 )) && [[ $mode != both ]];then
        timeout -k 2 120 ./replay "$initial" "$input" <measurement
    fi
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
if (( $# == 9 ));then echo "PASS slot $3 Uke ABL transform and command line agreement with and without chosen AVB";fi
echo "PASS host shared slot $3 selector, three AVB delivery modes and six rejected inputs"
