#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline ZIP64 assembly from an approved sign-standalone.sh output.
# Never invokes adb or fastboot. The complete super layout replaces both slots.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 10 ]] || {
    echo "Usage: $0 V4_DIR SUPER_DIR DTBO GEOMETRY RECOVERY_PREFIX SIGNED_DIR SIGNED_RECEIPT_SHA256 ROOT_KEY_SHA256 SLOT NEW_ZIP" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../image/axion-avb-signatures.sh"
v4=$(realpath -e "$1")
factory=$(realpath -e "$2")
dtbo=$(realpath -e "$3")
geometry=$(realpath -e "$4")
recovery=$(realpath -e "$5")
signed=$(realpath -e "$6")
slot=$9
out=$(realpath -e "$(dirname "${10}")")/$(basename "${10}")
[[ ! -e $out && ! -L $out && $out == *.zip && $slot =~ ^[ab]$ ]]
[[ $7 =~ ^[a-f0-9]{64}$ && $8 =~ ^[a-f0-9]{64}$ ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
[[ $(df --output=avail -B1 .|tail -1) -gt 30000000000 ]]
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
cp "$signed"/{request.txt,vbmeta.img,vbmeta_system.img} .
sha256sum request.txt vbmeta.img vbmeta_system.img >receipt
[[ $(digest receipt) == "$7" ]]
grep -Fxq 'uke-standalone-v1' request.txt
grep -Fxq "slot=$slot" request.txt
verify_avb_rsa vbmeta.img 4096 root.avbpubkey
[[ $(digest root.avbpubkey) == "$8" ]]
grep -Fxq "$8  root.avbpubkey" request.txt
grep -Fxq "$(digest vbmeta_system.img)  vbmeta_system.img" request.txt
grep -Fxq "$(digest "$geometry")  geometry.json" request.txt
grep -Fxq "$(digest "$recovery")  recovery.img" request.txt
[[ $(jq -er .product "$geometry") == uke ]]
images=(super vendor_boot init_boot dtbo boot vbmeta_system vbmeta)
cp --reflink=auto "$factory/super.img" .
cp --reflink=auto "$v4"/{boot,init_boot,vendor_boot}.img .
cp "$dtbo" dtbo.img
printf '%s\n' 'require product=uke' 'require unlocked=yes' 'require is-userspace=no' \
    'require slot-count=2' "require current-slot=$slot" 'require snapshot-update-status=none' >android-info.txt
echo 'version 1' >fastboot-info.txt
members=(android-info.txt fastboot-info.txt)
for name in "${images[@]}";do
    part=${name}_$slot
    if [[ $name == super ]];then part=super;fi
    bytes=$(jq -er --arg p "$part" '.partitions[$p]|select(type=="number" and .==floor and .>0 and .<=11274289152)' "$geometry")
    [[ -f $name.img && -s $name.img && ! -L $name.img && $(stat -c%s "$name.img") -le $bytes ]]
    if [[ $name != vbmeta ]];then grep -Fxq "$(digest "$name.img")  $name.img" request.txt;fi
    printf 'require partition-size:%s=0x%016X|0x%016x|0x%08X|0x%08x|0x%X|0x%x\n' \
        "$part" "$bytes" "$bytes" "$bytes" "$bytes" "$bytes" "$bytes" >>android-info.txt
    printf 'flash %s %s.img\n' "$part" "$name" >>fastboot-info.txt
    members+=("$name.img")
done
# The plan omits erase and slot commands. The host client may reselect the current slot.
zip -0qX archive.zip "${members[@]}"
unzip -Z1 archive.zip |cmp - <(printf '%s\n' "${members[@]}")
for member in "${members[@]}";do unzip -p archive.zip "$member"|cmp - "$member";done
mv -Tn archive.zip "$out"
[[ ! -e archive.zip ]]
