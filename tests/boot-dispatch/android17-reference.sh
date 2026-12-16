#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Requires privately supplied reference inputs. No image is installed or run.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 7 ]] || {
    echo "Usage: ${0##*/} INPUTS KERNEL_TREE CORE_ROOT RELEASE GEN_INIT_CPIO INSPECTOR ADAPTER" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
android=$repo/boot/initramfs/android
build=$android/prepare-android17-fragment.sh
profile=$android/evolutionx-uke-20260821.json
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
source=$(realpath -e -- "$1")
shift
runtime=("$@")
digest() { sha256sum < "$1" | cut -d' ' -f1; }
pin=$(digest "$profile")
for pass in a b; do
    "$build" --inspect "$profile" "$pin" "$source" "${runtime[@]}" "$work/$pass"
    (
        cd "$work/$pass"
        sha256sum --check --strict --quiet SHA256SUMS
        [[ $(find . -mindepth 1 | wc -l) == 2 ]]
        jq -e --arg release "${runtime[2]}" --arg pin "$pin" '
            .evidence_class=="inspection" and .profile_sha256==$pin and
            .android_api==37 and .device=="uke" and .release_id==$release and
            .avb_root_flags==3 and .avb_system_flags==0 and
            (.first_stage_module_names|index("dm_default_key")!=null and
                index("erofs")!=null and index("qcomtee")!=null)
        ' android-ramdisk.json >/dev/null
    )
done
diff -qr "$work/a" "$work/b"
reject() {
    local expected=$1
    shift
    if "$build" "$@" "${runtime[@]}" "$work/denied" > "$work/log" 2>&1; then
        echo 'Unexpected Android reference acceptance' >&2
        exit 1
    fi
    [[ ! -e $work/denied ]]
    grep -Fq "$expected" "$work/log" || { cat "$work/log" >&2; exit 1; }
}
reject 'verification flags must be zero' "$profile" "$pin" "$source"
reject 'Unexpected digest' --inspect "$profile" "$(printf '%064d' 0)" "$source"
mkdir "$work/inputs"
cp --reflink=auto -- "$source"/{init_boot.img,fstab.qcom,vbmeta.img,vbmeta_system.img} "$work/inputs/"
for file in init_boot.img fstab.qcom vbmeta.img vbmeta_system.img; do
    chmod u+w "$work/inputs/$file"
    printf X | dd of="$work/inputs/$file" conv=notrunc status=none
    reject "Unexpected digest for $file" --inspect "$profile" "$pin" "$work/inputs"
    cp -- "$source/$file" "$work/inputs/$file"
done
jq '.first_stage_fstab_sha256=.files["fstab.qcom"]' "$profile" > "$work/altered"
reject 'Unexpected first-stage fstab' --inspect "$work/altered" "$(digest "$work/altered")" "$source"
echo 'Reproducible Android 17 inspection and rejection of altered or ineligible inputs passed.'
