#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Only accept complete input sets paired with an independent recipe pin.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
inputs=$(realpath -e -- "$1")
case $2 in
    c6087a6faf9485577cca422b86317117bb7c51783149c0dbe936e5fab20287a0) name=axion-uke-20261123.json ;;
    599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be) name=axion-uke-20261208-gms.json ;;
    *) echo 'Unknown Android child digest' >&2; exit 1 ;;
esac
lock=$here/$name
jq -e --arg child "$2" '
    .schema_version==1 and .files["vbmeta_system.img"]==$child and
    .metadata_encryption=="wrappedkey_v0" and .tee_driver=="qcomtee" and
    .snapshot_backend=="dm-snapshot" and
    (if .profile_id=="axionos-2.9-20261208-gms-uke" then
        .files["vbmeta_system.img"]=="599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be" and
        .android_runtime_modules==["kernel/fs/erofs/erofs.ko.zst", "kernel/fs/fuse/fuse.ko.zst",
                                  "kernel/drivers/dma-buf/heaps/system_heap.ko.zst",
                                  "kernel/drivers/soc/qcom/qcom_stats.ko.zst",
                                  "kernel/sound/soundcore.ko.zst",
                                  "kernel/sound/core/snd.ko.zst",
                                  "kernel/sound/core/snd-seq-device.ko.zst",
                                  "kernel/sound/core/snd-rawmidi.ko.zst",
                                  "kernel/drivers/usb/gadget/function/usb_f_midi.ko.zst"]
     else
        .profile_id=="axionos-2.9-20261123-uke" and
        .files["vbmeta_system.img"]=="c6087a6faf9485577cca422b86317117bb7c51783149c0dbe936e5fab20287a0" and
        (has("android_runtime_modules")|not)
     end) and
    (.memory_modules | index("kernel/net/ipv4/tcp_bbr.ko.zst") != null)
' "$lock" >/dev/null
for name in init_boot.img fstab.qcom vbmeta_system.img; do
    file=$inputs/$name
    [[ -f $file && ! -L $file ]]
    expected=$(jq -er --arg name "$name" '.files[$name]' "$lock")
    [[ $expected =~ ^[0-9a-f]{64}$ && $(sha256sum < "$file" | cut -d' ' -f1) == "$expected" ]] ||
        { echo "Unmatched Android input $name" >&2; exit 1; }
done
# Retain hardware wrapping for both members of the Android encryption policy.
awk '
  $2=="/metadata" {if (++md!=1 || $3!="f2fs" || $5!~/(^|,)first_stage_mount(,|$)/) exit 1}
  $2=="/data" {
    if (++data!=1 || $3!="f2fs" || $4!~/(^|,)inlinecrypt(,|$)/ ||
        $5!~/(^|,)fileencryption=aes-256-xts:aes-256-cts:v2[+]inlinecrypt_optimized[+]wrappedkey_v0(,|$)/ ||
        $5!~/(^|,)metadata_encryption=aes-256-xts:wrappedkey_v0(,|$)/ ||
        $5!~/(^|,)keydirectory=\/metadata\/vold\/metadata_encryption(,|$)/) exit 1
  }
  END {if (md!=1 || data!=1) exit 1}
' "$inputs/fstab.qcom"
printf '%s\n' "$lock"
