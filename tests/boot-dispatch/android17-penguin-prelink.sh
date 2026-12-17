#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare the layered kernel builder against an independent core RPM report.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 10 ]] || {
    echo "Usage: $0 STAGED_PRODUCER REPORT GEN_INIT_CPIO TREE MODULE_ROOT CERT INSPECTOR ARM64_ADAPTER INPUTS INPUT_PIN" >&2
    exit 2
}
builder=$(realpath -e "$1/boot/initramfs/android/build-systemd-first-stage.sh")
reference=$(realpath -e "$2/android-ramdisk.json")
gen=$(realpath -e "$3")
tree=$(realpath -e "$4")
modules=$(realpath -e "$5")
cert=$(realpath -e "$6")
inspector=$(realpath -e "$7")
adapter=$(realpath -e "$8")
rom=$(realpath -e "$9")
export UKE_PENGUIN_INPUT_SHA256=${10}
release=${modules##*/}
digest() { sha256sum <"$1" |cut -d' ' -f1; }
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
cp "$rom"/{init,fstab.qcom,vbmeta_system.img,SHA256SUMS} .
child=$(digest vbmeta_system.img)
run() {
    bash "$builder" --inspect "$inspector" "$adapter" "$gen" "$tree" "$modules" "$cert" "$release" "$work" "$1" "$2"
}
run "$child" inspected
[[ $(find inspected -mindepth 1 -printf '%P\n') == android-ramdisk.json ]]
jq -e --arg pin "$UKE_PENGUIN_INPUT_SHA256" --arg child "$child" --slurpfile r "$reference" '
    def shared: {profile_id,device,android_api,release_id,architecture,missing_android_config,
        module_certificate_sha256,module_inventory_sha256,init_sha256,fstab_sha256,
        module_ramdisk_sha256,payload_sha256,first_stage_module_names,archive_bytes};
    .evidence_class=="inspection" and .input_manifest_sha256==$pin and .vbmeta_system_sha256==$child
        and .storage_admission=="uke-separate-fedora-v1" and .persist_block_readonly==true
        and (shared==($r[0]|shared))' inspected/android-ramdisk.json >/dev/null
reject() {
    if run "$1" refused >error 2>&1;then echo "Accepted $2" >&2;exit 1;fi
    [[ ! -e refused && ! -L refused ]]
}
refresh() {
    sha256sum init fstab.qcom vbmeta_system.img >SHA256SUMS
    UKE_PENGUIN_INPUT_SHA256=$(digest SHA256SUMS)
}
bad=$(printf '%064d' 0)
reject "$bad" wrong-child
UKE_PENGUIN_INPUT_SHA256=$bad reject "$child" wrong-inputs
chmod u+w fstab.qcom vbmeta_system.img SHA256SUMS
sed -i 's/ro,noload/rw/' fstab.qcom
refresh
reject "$child" writable-persist
cp "$rom/fstab.qcom" fstab.qcom
# The digest is re-pinned, but the signature must still reject this change.
byte=$(od -An -tu1 -j300 -N1 vbmeta_system.img)
printf '%b' "$(printf '\\%03o' "$((byte ^ 1))")" |
    dd of=vbmeta_system.img bs=1 seek=300 conv=notrunc status=none
refresh
reject "$(digest vbmeta_system.img)" changed-signature
echo "PASS $release staged PenguinOS prelink replay and input, fstab and signature controls"
