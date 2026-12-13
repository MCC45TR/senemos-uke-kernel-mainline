#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Verify both image sets for an AxionOS common-boot update on the host.
set -Eeuo pipefail
export LC_ALL=C
umask 077

cohort_options=()
if [[ ${1:-} == --diagnostic ]]; then
    cohort_options+=("$1")
    shift
fi
if [[ $# != 10 ]]; then
    printf 'Usage: %s [--diagnostic] RPM_TRUST_DB AVB_PUBLIC_KEY PREVIOUS_CORE PREVIOUS_SOURCE PREVIOUS_COHORT PREVIOUS_AVB_PIN CANDIDATE_CORE CANDIDATE_SOURCE CANDIDATE_COHORT CANDIDATE_AVB_PIN\n' "${0##*/}" >&2
    exit 64
fi

here=$(cd -- "$(dirname -- "$0")" && pwd)
trust=$1
public_key=$2
shift 2
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

verify_release() {
    local side=$1 core=$2 source_commit=$3 cohort=$4 receipt_pin=$5
    local core_before core_after core_sha256 manifest

    core_before=$(stat -Lc '%d:%i:%s:%y:%z' -- "$core")
    read -r core_sha256 _ < <(sha256sum -- "$core")
    bash "$here/verify-unified-boot-rpms.sh" "$core" "$trust" "$source_commit" "$work/$side" >&2
    manifest=$work/$side/unified-boot-manifest.json
    bash "$here/verify-axion-p3-cohort.sh" "${cohort_options[@]}" \
        "$work/$side" "$cohort/avb" "$receipt_pin" "$cohort/images" "$public_key" > "$work/$side.cohort.json"
    core_after=$(stat -Lc '%d:%i:%s:%y:%z' -- "$core")
    if [[ $core_before != "$core_after" ]]; then
        printf 'The %s Core RPM changed during verification.\n' "$side" >&2
        return 1
    fi
    jq -en --arg core_rpm_sha256 "$core_sha256" --slurpfile manifest "$manifest" \
        --slurpfile cohort "$work/$side.cohort.json" '
        $manifest[0] as $boot | $cohort[0] as $set |
        select($boot.boot.boot_sha256==$set.images["boot.img"]) |
        {$core_rpm_sha256, release_id:$boot.release_id, proof_source_commit:$boot.proof_source_commit,
         kernel_sha256:$boot.boot.kernel_sha256, module_inventory_sha256:$boot.module_inventory_sha256,
         evidence_class:$set.evidence_class, avb_receipt_sha256:$set.receipt_sha256,
         vbmeta_digest:$set.vbmeta_digest, images:$set.images}
    ' > "$work/$side.release.json"
}

verify_release previous "$1" "$2" "$3" "$4"
verify_release candidate "$5" "$6" "$7" "$8"
previous=$(jq -er '.release_id' "$work/previous.release.json")
candidate=$(jq -er '.release_id' "$work/candidate.release.json")
if [[ $previous == "$candidate" || $(printf '%s\n' "$previous" "$candidate" | sort -V | tail -n 1) != "$candidate" ]]; then
    printf 'The candidate common-boot release must be newer than the previous release.\n' >&2
    exit 1
fi

jq -en --slurpfile previous "$work/previous.release.json" --slurpfile candidate "$work/candidate.release.json" '
    $previous[0] as $from | $candidate[0] as $to |
    select($from.evidence_class==$to.evidence_class and ($from.images|keys)==($to.images|keys) and
        $from.images["boot.img"]!=$to.images["boot.img"] and $from.vbmeta_digest!=$to.vbmeta_digest) |
    {schema_version:1, evidence_class:$to.evidence_class,
     previous:($from | del(.evidence_class)), candidate:($to | del(.evidence_class)),
     changed_images:([$to.images | keys[] | select($from.images[.]!=$to.images[.])])}
'
