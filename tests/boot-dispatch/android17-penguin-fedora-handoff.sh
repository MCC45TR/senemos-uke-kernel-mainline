#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC entry point. Keep actual boot parameters on the Fedora tablet.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 7 && $2 =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ &&
   $3 =~ ^[ab]$ && $5 =~ ^[a-f0-9]{64}$ && $6 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 SSH_HELPER RELEASE SLOT CAPTURE_DIR ROOT_SHA256 CHILD_SHA256 DISPATCHER" >&2
    exit 2
}
helper=$(realpath -e -- "$1")
capture=$(realpath -e -- "$4")
dispatch=$(realpath -e -- "$7")
here=$(dirname "$(realpath -e "$0")")
# shellcheck disable=SC1091
source "$here/../../boot/image/avb-structure.sh"
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
for name in vbmeta vbmeta_system;do
    path=$capture/${name}_$3.img
    [[ -f $path && ! -L $path && $(stat -c%s "$path") == 131072 ]]
    cp -- "$path" "$name"
done
printf '%s  vbmeta\n%s  vbmeta_system\n' "$5" "$6" |sha256sum --strict --quiet -c -
for name in vbmeta vbmeta_system; do
    head -c8192 "$name" >prefix
    uke_avb_structure prefix >>chain
done
bytes=$(stat -c%s chain)
expected=$(sha256sum <chain |cut -d' ' -f1)
policy=accepted
if ! "$dispatch" --check-android-avb-policy vbmeta vbmeta_system 2>error;then
    grep -Fxq 'uke-boot-dispatch: Android AVB verification flags must be zero' error ||
        { cat error >&2; exit 1; }
    policy=nonzero_flags
fi

# Report only presence and equality. Never return a raw command line,
# device identifier, boot parameter value or a partition to the PC.
{
printf 'set -- %s %s %s %s %s %s\n' "$2" "$3" "$5" "$6" "$bytes" "$expected"
cat <<'FEDORA'
set -Eeuo pipefail
export LC_ALL=C
release=$1 slot=$2 root_pin=$3 child_pin=$4 bytes=$5 expected=$6
check_device(){
    [[ $EUID == 0 && $(uname -m) == aarch64 && $(uname -r) == "$release" &&
       $(getenforce) == Enforcing && $(systemctl is-system-running) == running ]]
    grep -zFxq xiaomi,uke /proc/device-tree/compatible
    grep -zFxq qcom,sm7675 /proc/device-tree/compatible
    ukectl update status --json | jq -e --arg s "$slot" --arg r "$release" '
        .complete and .current_slot==$s and .next_boot_slot==$s and
        .running_kernel==$r and .pending_slot_switch==false' >/dev/null
    local label node pin
    for label in vbmeta vbmeta_system;do
        pin=$root_pin
        if [[ $label == vbmeta_system ]];then pin=$child_pin;fi
        label=${label}_$slot
        node=$(lsblk -nrpo NAME,TYPE,PARTLABEL |awk -v l="$label" '$2=="part" && $3==l {print $1}')
        [[ $node =~ ^/dev/sd[a-z][0-9]+$ && -b $node &&
           $(readlink -e "/dev/disk/by-partlabel/$label") == "$node" &&
           $(readlink -e "/sys/class/block/${node##*/}") == /sys/devices/*/1d84000.ufshc/*/block/* &&
           $(blockdev --getsize64 "$node") == 131072 ]]
        printf '%s  %s\n' "$pin" "$node" |sha256sum --strict --quiet -c -
    done
}
observe(){
    awk -v mode="$1" -v slot="_$slot" -v bytes="$bytes" -v expected="$expected" '
        function field(k,v) {
            if (!(k in wanted)) return
            seen[k]++
            if ("=" v != "=" wanted[k]) bad[k]=1
        }
        function status(k) {
            return seen[k]>1 ? "duplicate" : bad[k] ? "different" : seen[k] ? "match" : "absent"
        }
        BEGIN {
            s="androidboot.slot_suffix"
            h="androidboot.vbmeta.hash_alg"
            n="androidboot.vbmeta.size"
            d="androidboot.vbmeta.digest"
            wanted[s]=slot; wanted[h]="sha256"; wanted[n]=bytes; wanted[d]=expected
        }
        mode=="config" {
            pos=index($0,"=")
            if (!pos) next
            key=substr($0,1,pos-1); value=substr($0,pos+1)
            gsub(/^[[:space:]]+|[[:space:]]+$/,"",key)
            gsub(/^[[:space:]]+|[[:space:]]+$/,"",value)
            if (value ~ /^".*"$/) value=substr(value,2,length(value)-2)
            field(key,value)
            next
        }
        {
            for (i=1;i<=NF;i++) {
                pos=index($i,"=")
                if (pos) field(substr($i,1,pos-1),substr($i,pos+1))
            }
        }
        END {
            printf "{\"slot\":\"%s\",\"hash_alg\":\"%s\",\"size\":\"%s\",\"digest\":\"%s\"}\n",
                status(s), status(h), status(n), status(d)
        }'
}
read_sources(){
    local command config chosen=null
    command=$(observe cmdline </proc/cmdline) || return 1
    config=$(observe config </proc/bootconfig) || return 1
    if [[ -e /proc/device-tree/chosen/bootargs ]]; then
        chosen=$(tr '\0' '\n' </proc/device-tree/chosen/bootargs |observe chosen) || return 1
    fi
    jq -cn --argjson c "$command" --argjson b "$config" --argjson f "$chosen" \
        '{cmdline:$c,bootconfig:$b,chosen:$f}'
}
check_device
report=$(read_sources)
[[ $report == "$(read_sources)" ]]
check_device
printf '%s\n' "$report"
FEDORA
} |timeout 40 bash "$helper" admin /dev/stdin >observation

# The chosen node is informative only. The dispatcher reads cmdline
# and bootconfig. Matching fields may be split between those files.
jq -esc --arg p "$policy" --arg s "$3" --arg r "$2" '
    def status: type=="object" and (keys==["digest","hash_alg","size","slot"]) and
        all(.[]; .=="absent" or .=="match" or .=="duplicate" or .=="different");
    select(length==1) | .[0] | select(keys==["bootconfig","chosen","cmdline"]) |
    select((.cmdline|status) and (.bootconfig|status) and (.chosen==null or (.chosen|status))) |
    . as $obs |
    (all("slot","hash_alg","size","digest"; . as $key |
        [$obs.cmdline[$key],$obs.bootconfig[$key]] |
        any(.=="match") and all(.=="match" or .=="absent"))) as $matches |
    {scope:"running-fedora-only",kernel:$r,slot:$s,header_policy:$p,
        sources:$obs,fields_match:$matches,installation_authorized:false}' observation
