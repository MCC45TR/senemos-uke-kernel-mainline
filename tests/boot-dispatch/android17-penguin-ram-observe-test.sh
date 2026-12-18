#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only test with a synthetic SSH transcript. No SSH or device access.
set -Eeuo pipefail
umask 077
[[ $# == 1 ]] || { echo "Usage: $0 GEOMETRY_JSON" >&2;exit 2; }
here=$(dirname "$(realpath -e "$0")")
observer=$here/android17-penguin-ram-observe.sh
unset LAYOUT
export GEOMETRY
GEOMETRY=$(realpath -e "$1")
temp=$(mktemp -d)
trap 'find "$temp" -depth -delete' EXIT
cd "$temp"
echo 0123456789abcdef >tag
cat >helper <<'HELPER'
set -Eeuo pipefail
script=$(cat)
if [[ $1 == 'bash -s' ]];then
    jq -c --arg mode "$MODE" '
        {id:("a"*64),root:"userdata",kernel:"7.3.9-3-unstable",slot:"a",bootloader_mode:"registered",
         pmic_keys:"present",parts:((.partitions+{ssd:32768})|to_entries)} |
        if $mode=="root" then .root="linux" else . end |
        if env.LAYOUT then .root="linux" | .layout=env.LAYOUT |
            .parts|=(from_entries|.userdata=env.DATA_BYTES|.userdata|=tonumber |
                .linux=68719476736 | .uke_boot_state=4194304 | to_entries)
        else . end' "$GEOMETRY"
elif [[ $1 == 'bash -s -- 0123456789abcdef' && $script == *'fingerprint()'* ]];then
    jq -cn --arg mode "$MODE" '
       {kernel:"7.3.9-3-unstable",slot:"a",boot:("b"*64),unit:("c"*64),installed_image:("d"*64),
        header:4,console_bytes:2097152} |
       if $mode!="same" then .boot=("e"*64) else . end |
       if $mode=="slot" then .slot="b"
       elif $mode=="kernel" then .kernel="7.3.9-5-unstable"
       elif $mode=="unit" then .unit=("f"*64)
       elif $mode=="image" then .installed_image=("a"*64)
       elif $mode=="console" then .console_bytes=0 else . end'
elif [[ $1 == 'bash -s -- 0123456789abcdef' && $script == *'read_console()'* ]];then
    echo query >>calls
    [[ $MODE == return ]]
    echo NO_TEE
elif [[ $1 == 'bash -s -- 0123456789abcdef' && $script == *'uncorrelated'* ]];then
    journalctl(){ cat sample; }
    export -f journalctl
    bash -s -- 0123456789abcdef <<<"$script"
else
    exit 1
fi
HELPER
observe(){ MODE=$1 bash "$observer" "$2" helper "$GEOMETRY" tag before >result 2>&1; }
observe same --before
if observe same --before;then exit 1;fi
for wrong in same slot kernel unit image root console;do
    if observe "$wrong" --after;then exit 1;fi
    [[ ! -e calls ]]
done
cp before good
cat good good >before
if observe return --after;then exit 1;fi
jq 'del(.boot)' good >before
if observe return --after;then exit 1;fi
[[ ! -e calls ]]
cp good before
if observe missing --after;then exit 1;fi
observe return --after
grep -Fxq 'Captured RAM startup result NO_TEE and restart request' result
[[ $(wc -l <calls) == 2 ]]
echo 'PASS changed boot, matching tablet and image, missing results and invalid receipts'
partial(){
    if observe truncated --after;then exit 1;fi
    grep -Fxq "$1" result
    ! grep -q private result
}
unknown='No usable diagnostic console. Startup outcome unknown.'
printf '%s\n' '[    0.000000] Linux version 7.3.9-uke-local (private)' \
    '[    0.000000] Kernel command line: console=tty0 console=ttyAMA0,115200n8 panic=10 rdinit=/init' >sample
partial 'Partial console only (uncorrelated kernel incomplete). Startup outcome unknown.'
echo '[    0.300000] Run /init as init process' >>sample
partial 'Partial console only (uncorrelated init-request incomplete). Startup outcome unknown.'
echo '[    0.400000] UKE_RAM_0123456789abcdef START' >>sample
partial 'Partial console only (tagged start incomplete). Startup outcome unknown.'
echo '[    0.500000] UKE_RAM_0123456789abcdef NO_TEE' >>sample
echo '[    0.600000] Kernel panic - not syncing: private' >>sample
partial 'Partial console only (tagged result fault). Startup outcome unknown.'
cp sample valid
for change in 's/0123/1234/g' 's/NO_TEE/UNKNOWN/' 's/7.3.9-uke-local/other/' '/Kernel command/d';do
    sed "$change" valid >sample
    partial "$unknown"
done
cat valid valid >sample
partial "$unknown"
echo 'PASS partial console stages, redaction and invalid or mixed boot diagnostics'

# A recovery plan can shrink userdata without changing the original
# Android geometry file. Model a 4 KiB UFS logical unit and a 64 GiB root.
base=$((2961408*4096))
pool=$(jq -er .partitions.userdata "$GEOMETRY")
export DATA_BYTES=$((pool/1048576*1048576-68719476736-4194304))
state=$((base+DATA_BYTES))
linux=$((state+4194304))
uuid=00000000-0000-4000-8000-0000000000
export LAYOUT
LAYOUT=$({
    printf 'super %s31\n' "$uuid"
    printf 'userdata\t32\t%s\t%s\t%s32\n' "$base" "$DATA_BYTES" "$uuid"
    printf 'uke_boot_state\t33\t%s\t4194304\t%s33\n' "$state" "$uuid"
    printf 'linux\t34\t%s\t68719476736\t%s34\n' "$linux" "$uuid"
} |sha256sum |cut -c1-64)
jq -n --arg u "$uuid" --argjson base "$base" --argjson pool "$pool" --argjson data "$DATA_BYTES" '
    def row($label;$index;$offset;$bytes;$fs):
        {label:$label,role:$label,index:$index,offset:$offset,bytes:$bytes,attributes:0,
         start_lba:($offset/4096),end_lba:(($offset+$bytes)/4096-1),filesystem:$fs,partuuid:($u+($index|tostring))};
    {schema:1,format:"ure-multiboot-plan",operation:"multiboot.setup",
     request:{format:"uke-android-fedora-request",action:"setup",keep_userdata:true,userdata_filesystem:"f2fs"},
     target_identity:{logical_sector_bytes:4096},
     pool:{source:"ORIGINAL_USERDATA_ONLY",original_bytes:$pool,bytes:(($pool/1048576|floor)*1048576),offset:$base},
     boot_registration:{super:($u+"31"),userdata:($u+"32"),uke_boot_state:($u+"33"),linux:($u+"34")},
     new_rows:[row("userdata";32;$base;$data;"f2fs"),row("uke_boot_state";33;$base+$data;4194304;"raw"),
               row("linux";34;$base+$data+4194304;68719476736;"ext4")]}' >plan
digest(){ sha256sum <"$1"|cut -c1-64; }
split(){ MODE=$1 bash "$observer" "$2" helper "$GEOMETRY" tag migrated "${@:3}" >result 2>&1; }
if split same --before;then exit 1;fi
split same --before plan "$(digest plan)" || { cat result;exit 1; }
split return --after plan "$(digest plan)"
grep -Fxq 'Captured RAM startup result NO_TEE and restart request' result
if grep -Fq "$uuid" migrated;then exit 1;fi
: >calls
for change in '.new_rows[2].index=35' '.new_rows[1].offset+=4096' '.pool.original_bytes-=4096' \
    '.boot_registration.super|=sub("31$";"30")' '.request.userdata_filesystem="ext4"' \
    '.new_rows+= [.new_rows[2]]' '.new_rows|=reverse' '.new_rows[2].partuuid=.new_rows[1].partuuid';do
    jq "$change" plan >mutated
    if split return --after mutated "$(digest mutated)";then exit 1;fi
    grep -q 'USB observation stopped' result
done
if split return --after plan "$(digest mutated)";then exit 1;fi
grep -q 'split plan digest differs' result
jq '.extra=true' plan >mutated
if split return --after mutated "$(digest mutated)";then exit 1;fi
grep -q 'Return identity, slot or image changed' result
[[ ! -s calls ]]
echo 'PASS split Fedora return, pinned plan, partition identity, placement and original capacity'
