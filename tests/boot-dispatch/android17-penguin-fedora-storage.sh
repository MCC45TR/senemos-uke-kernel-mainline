#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Stream a read-only observation to the already running Fedora
# tablet. The helper accepts "admin /dev/stdin". No Android boot approval.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 5 && $2 =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ && $3 =~ ^[ab]$ &&
    $4 =~ ^[a-f0-9]{64}$ && $5 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 SSH_HELPER RELEASE SLOT CONFIG_SHA256 QCOMTEE_ZST_SHA256" >&2;exit 2
}
helper=$(realpath -e "$1")
{
printf 'set -- %s %s %s %s\n' "$2" "$3" "$4" "$5"
cat <<'FEDORA'
set -Eeuo pipefail
export LC_ALL=C
release=$1 slot=$2
[[ $EUID == 0 && $(uname -m) == aarch64 && $(uname -r) == "$release" ]]
grep -zFxq xiaomi,uke /proc/device-tree/compatible
grep -zFxq qcom,sm7675 /proc/device-tree/compatible
[[ $(getenforce) == Enforcing && $(systemctl is-system-running) == running ]]
grep -Fxq 'androidboot.bootdevice = "1d84000.ufshc"' /proc/bootconfig
grep -Fxq 'androidboot.boot_devices = "soc/1d84000.ufshc"' /proc/bootconfig
grep -Fxq 'androidboot.verifiedbootstate = "orange"' /proc/bootconfig
check_slot(){
    ukectl update status --json |jq -e --arg r "$release" --arg s "$slot" '
        .complete and .running_kernel==$r and .current_slot==$s and
        .next_boot_slot==$s and .pending_slot_switch==false' >/dev/null
}
check_slot
base=/usr/lib/modules/$release
module=$base/kernel/drivers/tee/qcomtee/qcomtee.ko.zst
cfg=$base/config
[[ $(realpath -e "$(modinfo -n qcomtee)") == "$module" ]]
for file in "$cfg" "$module";do
    owner=$(rpm -qf --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH} %|RSAHEADER?{yes}:{no}|' "$file")
    [[ $owner == "senemos-uke-linux-kernel-mainline-dev-core ${release%-unstable}.fc"*' aarch64 yes' &&
        $owner != *$'\n'* ]]
done
printf '%s  %s\n' "$3" "$cfg" "$4" "$module" |sha256sum --strict --quiet -c - >&2
gzip -dc /proc/config.gz |cmp - "$cfg"
for option in TEE=y QCOMTEE=m QCOM_SCM=y MODULE_SIG_FORCE=y BLK_DEV_BSG=y SCSI_UFS_BSG=y;do
    grep -Fxq "CONFIG_$option" "$cfg"
done
[[ $(< /sys/module/qcomtee/initstate) == live && -z $(< /sys/module/qcomtee/taint) &&
   -n $(< /sys/module/qcomtee/srcversion) &&
   $(< /sys/module/qcomtee/srcversion) == "$(modinfo -F srcversion "$module")" &&
   $(readlink -e /sys/bus/platform/devices/qcomtee/driver) == /sys/bus/platform/drivers/qcomtee &&
   $(< /sys/class/tee/tee0/implementation_id) == 4 && -c /dev/tee0 &&
   $(readlink -e /sys/class/bsg/ufs-bsg0) == /sys/devices/*/1d84000.ufshc/* && -c /dev/bsg/ufs-bsg0 ]]
[[ $(< /sys/module/qcom_ice/parameters/use_wrapped_keys) == Y ]]
# Resolve the real parent LU. Never open userdata, metadata or persist.
root=$(findmnt -n -o SOURCE /)
[[ $root =~ ^/dev/sd[a-z][0-9]+$ ]]
table=$(lsblk -nrpo NAME,TYPE,PARTLABEL)
role=$(awk -v dev="$root" '$1==dev && $2=="part" {print $3}' <<<"$table")
[[ $role == linux || $role == userdata ]]
partition(){
    local node
    node=$(awk -v label="$1" '$2=="part" && $3==label{print $1}' <<<"$table")
    [[ $node =~ ^/dev/sd[a-z][0-9]+$ && -b $node &&
       $(readlink -e "/dev/disk/by-partlabel/$1") == "$node" &&
       $(readlink -e "/sys/class/block/${node##*/}") == /sys/devices/*/1d84000.ufshc/*/block/* ]] || return 1
    printf '%s\n' "$node"
}
data=$(partition userdata)
[[ $(partition "$role") == "$root" ]]
parent=$(dirname "$(readlink -e "/sys/class/block/${data##*/}")")
crypto=$parent/queue/crypto
slots=$(< "$crypto/num_keyslots")
bits=$(< "$crypto/max_dun_bits")
aes=$(< "$crypto/modes/AES-256-XTS")
[[ $(< "$crypto/hw_wrapped_keys") == supported && $slots =~ ^[1-9][0-9]{0,8}$ &&
   $bits =~ ^[1-9][0-9]{0,8}$ && $bits -ge 64 && $aes =~ ^0x[0-9a-fA-F]{1,8}$ ]]
((aes & 4096))
missing=()
for label in linux metadata super persist uke_boot_state;do
    if ! partition "$label" >/dev/null;then missing+=("$label");fi
done
metadata_type=unknown
if node=$(partition metadata);then
    # The udev database is an observation only. The dispatcher separately
    # validates the actual superblocks before committing to Android.
    observed=$(udevadm info --query=property --name="$node" |sed -n 's/^ID_FS_TYPE=//p')
    case $observed in ext4|f2fs) metadata_type=$observed;; esac
fi
check_slot
jq -cn --arg kernel "$release" --arg slot "$slot" --arg role "$role" --arg missing "${missing[*]}" \
    --arg metadata "$metadata_type" --argjson slots "$slots" --argjson bits "$bits" '
    {scope:"running-fedora-only",kernel:$kernel,slot:$slot,root:$role,qtee_implementation:4,
     ufs_bsg:true,wrapped_keys:true,slots:$slots,dun_bits:$bits,xts_4096:true,
     metadata_udev:$metadata,missing_or_ambiguous:($missing|split(" ")),installation_authorized:false}'
FEDORA
} |timeout 35 bash "$helper" admin /dev/stdin
