#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Join the existing read-only Uke slot and firmware measurements on the host.
set -euo pipefail
export LC_ALL=C

fail() { printf '%s\n' "$1" >&2; exit 65; }

observe_only=false
if [[ ${1:-} == --no-call-observed ]]; then
    observe_only=true
    shift
fi
if [[ $# != 3 || ! -f $1 || ! -f $2 || ! -f $3 ]]; then
    echo 'Usage: verify-uke-el2-trial-context.sh [--no-call-observed] SLOT_RECEIPT FIRMWARE_RECEIPT FIRMWARE_MANIFEST' >&2
    exit 64
fi
slot_receipt=$1 firmware_receipt=$2 manifest=$3

field() {
    awk -v key="$2=" 'index($0,key)==1 {seen++; value=substr($0,length(key)+1)}
        END {if (seen!=1 || value=="") exit 1; print value}' "$1"
}

slot_boot=$(field "$slot_receipt" /proc/sys/kernel/random/boot_id_sha256) || fail 'Missing slot receipt boot identity'
firmware_boot=$(field "$firmware_receipt" boot_sha256) || fail 'Missing firmware receipt boot identity'
[[ $slot_boot =~ ^[0-9a-f]{64}$ && $slot_boot == "$firmware_boot" ]] || fail 'Slot and firmware receipts refer to different boots'

release=$(field "$slot_receipt" kernel_release) || fail 'Missing slot receipt kernel release'
root=$(field "$slot_receipt" root) || fail 'Missing slot receipt root layout'
suffix=$(field "$slot_receipt" androidboot.slot_suffix) || fail 'Missing bootloader slot suffix'
[[ $suffix =~ ^_[ab]$ && $root == PARTLABEL=userdata ]] || fail 'Expected a Uke A/B userdata boot'
slot=${suffix#_}

slots=$(awk '/^\{/ {line=$0; seen++} END {if(seen!=1) exit 1; print line}' "$slot_receipt") ||
    fail 'Missing unique native slot status'
fallback=$(jq -er --arg release "$release" --arg slot "$slot" '
    select(.current_slot == $slot and .next_boot_slot == $slot and .pending_slot_switch == false
        and .current_slot_source == "bootloader_and_kernel_hash"
        and .approval.state == "accepted" and .approval.accepted_kernel == $release
        and .approval.accepted_slot == $slot and .approval.accepted_kernel_verified == true
        and ([.slots[].slot] | sort) == ["a", "b"]
        and any(.slots[]; .slot == $slot and .bootable == true and .kernel_release == $release))
    | .slots[] | select(.slot != $slot and .bootable == true and .successful != false
        and (.kernel_release | type == "string" and length > 0))
    | {slot, bootable, successful, kernel_release}
' <<< "$slots") || fail 'Native slot status lacks an accepted running slot and a bootable fallback'

actual=$(awk '
    /^(timestamp_utc|boot_sha256)=/ {next}
    NF==3 {print $1, $2, $3; count++; next}
    {invalid=1} END {if (invalid || count != 8) exit 1}
' "$firmware_receipt") || fail 'Incomplete firmware prefix receipt'
jq -e '.schema_version == 1 and .target.board == "uke" and .target.soc == "SM7675"' \
    "$manifest" >/dev/null || fail 'Expected a Uke SM7675 firmware manifest'
if [[ $observe_only == true ]]; then
    fingerprint=$(jq -er --arg slot "$slot" --arg boot "$slot_boot" --arg release "$release" '
        .active_slot_a_observation
        | select(.boot_slot == $slot and .boot_sha256 == $boot and .kernel_release == $release)
        | .prefix_fingerprint_sha256 | select(test("^[0-9a-f]{64}$"))
    ' "$manifest") || fail 'Missing observed active-slot fingerprint for this boot'
    digest=$(sort <<< "$actual" | sha256sum)
    [[ ${digest%% *} == "$fingerprint" ]] || fail 'Active firmware prefixes differ from the observed fingerprint'
    firmware=$(jq -nc --arg fingerprint "$fingerprint" '
        {oem_build:null,catalog_sha256:null,matched_prefixes:8,
         identity_basis:"observed-active-slot",fingerprint_sha256:$fingerprint,firmware_handoff_asserted:false}')
else
    prefixes=$(jq -er '
        .current.catalog_comparison.matched_partitions
        | select(keys == ["abl", "devcfg", "hyp", "tz", "uefi", "uefisecapp", "xbl", "xbl_config"])
        | to_entries[] | select(.value.bytes > 0 and .value.bytes == (.value.bytes | floor)
            and (.value.sha256 | test("^[0-9a-f]{64}$")))
        | [.key, .value.bytes, .value.sha256] | join(" ")
    ' "$manifest") || fail 'Missing OEM prefix catalogue'
    [[ $(wc -l <<< "$prefixes") == 8 ]] || fail 'Incomplete OEM prefix catalogue'
    cmp -s <(sort <<< "$prefixes") <(sort <<< "$actual") || fail 'Active firmware prefixes differ from the OEM catalogue'
    build=$(jq -er '.current.oem_build | select(type == "string" and length > 0)' "$manifest")
    catalog=$(jq -er '.current.catalog_comparison.catalog_sha256 | select(test("^[0-9a-f]{64}$"))' "$manifest")
    firmware=$(jq -nc --arg build "$build" --arg catalog "$catalog" '
        {oem_build:$build,catalog_sha256:$catalog,matched_prefixes:8}')
fi

slot_time=$(field "$slot_receipt" timestamp_utc) || fail 'Missing slot observation time'
firmware_time=$(field "$firmware_receipt" timestamp_utc) || fail 'Missing firmware observation time'
utc='^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$'
[[ $slot_time =~ $utc && $firmware_time =~ $utc ]] || fail 'Expected UTC observation timestamps'
jq -n --arg boot "$slot_boot" --arg release "$release" --arg slot "$slot" \
    --arg root "$root" --arg slot_time "$slot_time" --arg firmware_time "$firmware_time" \
    --argjson firmware "$firmware" --argjson fallback "$fallback" '
    {schema_version:1,boot_sha256:$boot,running_kernel:$release,active_slot:$slot,root:$root,
     slot_observed_utc:$slot_time,firmware_observed_utc:$firmware_time,fallback:$fallback,
     firmware:$firmware}
'
