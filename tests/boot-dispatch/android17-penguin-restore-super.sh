#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Rehearse a complete replacement on private regular files, never a device.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] || {
    echo "Usage: $0 PRIVATE_SUPER_ZST RAW_SHA256 SHARED_SUPER_DIR SUMS_SHA256" >&2
    exit 2
}
[[ -f $1 && -O $1 && ! -L $1 && $(stat -c%a "$1") == 600 &&
   -d $3 && ! -L $3 && $2 =~ ^[0-9a-f]{64}$ && $4 =~ ^[0-9a-f]{64}$ ]]
input=$(realpath -e "$1")
here=$(dirname "$(realpath -e "$0")")
raw_pin=$2
super=$(realpath -e "$3")
size=11274289152
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
[[ $(stat -f -c%T .) != tmpfs ]]
(( $(df -B1 --output=avail . |tail -1)>40*1024*1024*1024 ))
digest(){ sha256sum <"$1" |cut -c1-64; }
for f in SHA256SUMS layout.txt logical.sha256 shared-super.json super.img;do
    [[ -f $super/$f && ! -L $super/$f ]]
    cp --reflink=always "$super/$f" "$f"
done
[[ $(digest SHA256SUMS) == "$4" ]]
sha256sum super.img layout.txt logical.sha256 shared-super.json |cmp - SHA256SUMS
bash "$here/../../boot/android17/penguin/shared-layout.sh" shared-super.json layout.txt logical.sha256
empty=$(jq -r '.empty_slot // ""' shared-super.json)
restore(){
    # Bound the decompressor even when the source is malformed.
    (ulimit -f $((size/1024));zstd -qdc -- "$input" >trial)
    [[ $(stat -c%s trial) == "$size" && $(digest trial) == "$raw_pin" ]]
    for slot in 0 1 2;do
        lpdump --slot="$slot" trial |tail -n+2 >map
        if [[ ! -e original ]];then mv map original;else cmp map original;fi
    done
    grep -Fxq "  Size: $size bytes" original
    awk '/^super: / {sub(/:$/,"",$4); print $5, $2, $4}' original >extents
    cmp extents - <<'END'
system_a 2048 16779264
fedora_esp 16779264 17827840
fedora_boot 17827840 22020096
END
    for row in '2048 16777216 swap linux_swap' '16779264 1048576 vfat FEDORA_EFI' '17827840 4192256 ext4 FEDORA_BOOT';do
        read -r start sectors fs label <<<"$row"
        opts=(-p -O "$((start*512))" -S "$((sectors*512))" -o value)
        [[ $(blkid "${opts[@]}" -s TYPE trial) == "$fs" &&
           $(blkid "${opts[@]}" -s LABEL trial) == "$label" ]]
    done
}
restore
echo 'Verified original Uke swap, ESP and boot volumes'
(ulimit -f $((size/1024));simg2img super.img candidate)
[[ $(stat -c%s candidate) == "$size" ]]
dd if=candidate of=trial bs=4M conv=notrunc,fsync status=none
cmp candidate trial
for slot in 0 1 2;do
    lpdump --slot="$slot" trial |tail -n+2 |cmp - <(tail -n+2 layout.txt)
done
for slot in a b;do
    index=0
    if [[ $slot == b ]];then index=1;fi
    for part in system system_ext product vendor odm system_dlkm vendor_dlkm;do
        name=${part}_$slot
        lpunpack --slot="$index" --partition="$name" trial . >unpack.log 2>&1
        if [[ $slot == "$empty" ]];then
            [[ -f $name.img && ! -s $name.img ]]
        else
            [[ -s $name.img ]]
            sha256sum "$name.img" >>observed
        fi
        unlink "$name.img"
    done
done
cmp observed logical.sha256
echo 'Verified both PenguinOS groups in the replaced copy'
restore
echo 'PASS complete original super digest and volumes restored on PC'
