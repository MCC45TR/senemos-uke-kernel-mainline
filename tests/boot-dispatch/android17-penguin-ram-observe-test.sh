#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only test with a synthetic SSH transcript. No SSH or device access.
set -Eeuo pipefail
umask 077
[[ $# == 1 ]] || { echo "Usage: $0 GEOMETRY_JSON" >&2;exit 2; }
here=$(dirname "$(realpath -e "$0")")
observer=$here/android17-penguin-ram-observe.sh
export GEOMETRY=$(realpath -e "$1")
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
        if $mode=="root" then .root="linux" else . end' "$GEOMETRY"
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
