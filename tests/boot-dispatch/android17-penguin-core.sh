#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run offline with the nine inputs to core-first-stage.sh. No RPM installation.
set -Eeuo pipefail
export LC_ALL=C
umask 077
extra=()
if [[ ${1:-} == --dlkm ]];then
    extra=(--dlkm "$(realpath -e "$2")")
    shift 2
fi
[[ $# == 9 ]] || exit 2
repo=$(cd "$(dirname "$0")/../.." && pwd)
builder=$repo/boot/android17/penguin/core-first-stage.sh
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
args=("$@")
for run in first again;do
    bash "$builder" --inspect "${extra[@]}" "${args[@]}" "$work/$run"
    (cd "$work/$run"
     sha256sum --strict --quiet -c SHA256SUMS
     [[ ! -e first-stage.cpio.gz && $(wc -l <modules.sha256) == 35 ]]
     jq -e --arg rpm "$3" --arg init "$8" '.evidence_class=="inspection" and
        .core_rpm_sha256==$rpm and .init_sha256==$init and
        .first_stage_module_names[7:9]==["qcom_ice","ufs_qcom"]' android-ramdisk.json >/dev/null
     options=$(printf 'options qcom_ice use_wrapped_keys=1\n'|sha256sum|cut -d' ' -f1)
     grep -Eq "^$options  lib/modules/[^/]+/modules[.]options$" ramdisk.sha256
     if (( ${#extra[@]} ));then
         [[ $(wc -l <all-modules.sha256) == 60 ]]
         grep -Fxf modules.sha256 all-modules.sha256 | cmp - modules.sha256
         for p in system_dlkm vendor_dlkm;do
             receipt=${p/_/-}.txt
             [[ ! -e $p.img ]]
             grep -Fxq 'evidence_class=inspection' "$receipt"
             grep -Fxq "$3  core.rpm" "$receipt"
             grep -Fxq "$(sha256sum <all-modules.sha256 |cut -d' ' -f1)  complete/modules.sha256" "$receipt"
             grep -Eq "^[a-f0-9]{64}  $p[.]img$" "$receipt"
         done
     fi)
done
diff -qr "$work/first" "$work/again"
reject() {
    if bash "$builder" "$@" "$work/refused" >"$work/error" 2>&1;then
        echo 'Unexpected signed ramdisk acceptance' >&2;exit 1
    fi
    [[ ! -e $work/refused && ! -L $work/refused ]]
}
bad=$(printf '%064d' 0)
args[2]=$bad
reject --inspect "${args[@]}"
grep -Fq 'Digest mismatch for core.rpm' "$work/error"
args[2]=$3
args[7]=$bad
reject --inspect "${args[@]}"
grep -Fq 'Digest mismatch for init' "$work/error"
args[7]=$8
mkdir "$work/empty-db"
reject --inspect "$work/empty-db" "${args[@]:1}"
if jq -e '.missing_android_config|length>0' "$work/first/android-ramdisk.json" >/dev/null;then
    reject "${extra[@]}" "${args[@]}"
    grep -Fxq 'Signed kernel lacks required Android settings:' "$work/error"
    jq -r '.missing_android_config[]' "$work/first/android-ramdisk.json" |
        cmp - <(sed '1,/^Signed kernel lacks required Android settings:$/d' "$work/error")
else
    bash "$builder" "${extra[@]}" "${args[@]}" "$work/ready"
    (cd "$work/ready";sha256sum --strict --quiet -c SHA256SUMS
     [[ $(sha256sum <first-stage.cpio.gz | cut -d' ' -f1) == "$(jq -er .payload_sha256 ../first/android-ramdisk.json)" ]]
     if (( ${#extra[@]} ));then
         for p in system_dlkm vendor_dlkm;do
             sha256sum "$p.img" |cmp - <(tail -1 "../first/${p/_/-}.txt")
         done
     fi)
fi
echo 'PASS signed core inspection, repeatability, trust, input pins and Android configuration'
