#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline check of extracted shared boot inputs after verifying the signed RPM.
# No mounts, writes to the device, private keys or Android credentials required.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || {
    echo "Usage: ${0##*/} EXTRACTED_IMAGE_CONFIG ANDROID_RAMDISK_JSON FIRST_STAGE_CPIO_GZ" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
layer=$here/../../kernel/patches/boot/uke-axion-memory-738
for input in "$@"; do [[ -s $input && -f $input && ! -L $input ]]; done
(cd "$layer"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$layer/axion-config.sh" --verify "$1"
# Require a single shared systemd command line. Exclude provisioning images.
awk '
    /^CONFIG_CMDLINE=/ {
        count++
        if ($0!~/^CONFIG_CMDLINE="rdinit=\/usr\/lib\/systemd\/systemd root=PARTLABEL=linux .* senemos[.]boot=shared-v1"$/ ||
            gsub(/ senemos[.]boot=/,"")!=1) exit 1
    }
    END { if (count!=1) exit 1 }
' "$1"
digest=$(sha256sum < "$3" | cut -d ' ' -f1)
size=$(stat -c %s -- "$3")
jq -se --arg digest "$digest" --argjson size "$size" \
    --slurpfile lock "$layer/axion-uke-20261208-gms.json" '
    $lock[0] as $p |
    length==1 and (.[0] |
      .schema_version==1 and .role=="combined" and .architecture=="aarch64" and
      .profile_id==$p.profile_id and .fastboot_sha256==$p.fastboot_sha256 and
      .donor_fstab_sha256==$p.files["fstab.qcom"] and .fstab_sha256==$p.system_chain_fstab_sha256 and
      .compressed_bytes==$size and .payload_sha256==$digest and
      .storage_admission=="uke-separate-fedora-v1" and .persist_block_readonly==true and
      .metadata_encryption=="wrappedkey_v0" and .tee_driver=="qcomtee" and
      .memory_modules==$p.memory_modules and .android_runtime_modules==$p.android_runtime_modules and
      (.first_stage_module_names as $m |
       ($m|type)=="array" and ($m|unique|length)==($m|length) and
       (["dm_mod","dm_verity","dm_default_key","dm_snapshot","qcom_ice","qcomtee","ufs_qcom",
         "zram","tcp_bbr","erofs","fuse","system_heap","qcom_stats","libcomposite",
         "soundcore","snd","snd_seq_device","snd_rawmidi","usb_f_midi"] - $m)==[] and
       ($m|index("snd_rawmidi")) < ($m|index("usb_f_midi")) and
       ($m|index("libcomposite")) < ($m|index("usb_f_midi"))))
' "$2" >/dev/null
echo 'AxionOS GMS kernel config and first-stage receipt match the pinned storage and memory profile.'
