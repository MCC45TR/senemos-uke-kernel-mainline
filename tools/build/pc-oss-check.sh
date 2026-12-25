#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare installed source provenance with the independently pinned input.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 ]]
release=$1 digests=$2 composition=$3 modules=$4
jq -e --arg release "$release" '.kernel_release==$release' "$composition" >/dev/null
check_archive() {
    local field=$1 file=$2 digest
    digest=$(awk -v f="$file" '$2==f {print $1}' "$digests")
    [[ $digest =~ ^[a-f0-9]{64}$ ]]
    jq -e --arg key "${field}_archive_sha256" --arg digest "$digest" \
        '.publication[$key]==$digest' "$composition" >/dev/null
}
check_archive gem_wc uke-gem-wc-738.tar.xz
if [[ $release == 7.4.0-*-unstable ]];then
    check_archive linux_739 uke-739.tar.xz
    check_archive linux_740 linux-7.4.tar.xz
    check_archive uke_740 uke-740.tar.xz
fi
if ! grep -Fq '  uke-oss-runtime-738.tar.xz' "$digests";then
    jq -e '.publication.oss_runtime_archive_sha256 == null' "$composition" >/dev/null
    exit 0
fi
check_archive wlan_pno uke-wlan-pno-738.tar.xz
check_archive fastrpc_controllers uke-fastrpc-controllers-738.tar.xz
check_archive compressed_geometry uke-compressed-geometry-738.tar.xz
check_archive oss_runtime uke-oss-runtime-738.tar.xz
here=$(dirname "$(realpath -e "$0")")
bash "$here/pc-oss-groups.sh" "$modules"
wifi=$modules/kernel/drivers/net/wireless/ath/ath11k/ath11k.ko.zst
modinfo -F parmtype "$wifi" |grep -Fx 'wcn6750_beacon_filter:bool'
zstd -qdc "$wifi" |strings |grep '^twt_fw_' |sort -u >wifi-counters
printf '%s\n' twt_fw_{add,del,disable,enable,pause,resume}_{ok,other} twt_fw_malformed |sort |cmp - wifi-counters
for alias in ipt_connbytes ip6t_connbytes;do
    modinfo -F alias "$modules/kernel/net/netfilter/xt_connbytes.ko.zst" |grep -Fx "$alias"
done
echo 'Verified OSS source digests, Focus Pen symbols, WLAN controls and connection accounting aliases'
