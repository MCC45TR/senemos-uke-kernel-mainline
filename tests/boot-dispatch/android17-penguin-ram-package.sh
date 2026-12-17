#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline transient boot wrapper. No flash targets, installer or device commands.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 5 && $EUID != 0 && $2 =~ ^[a-f0-9]{64}$ && $4 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 RAM_BUILD IMAGE_SHA FEDORA_RECEIPT RECEIPT_SHA NEW_DIR" >&2;exit 2
}
here=$(dirname "$(realpath -e "$0")")
base=$(realpath -e "$1")
receipt=$(realpath -e "$3")
out=$(realpath -m "$5")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir result
cp --reflink=auto "$base/senemos-son/Image" Image
cp "$receipt" before.json
printf '%s  Image\n%s  before.json\n' "$2" "$4" |sha256sum --strict --quiet -c -
tag=$(<"$base/tag")
jq -e --arg tag "$tag" '
    .tag==$tag and .header==4 and .os_version=="17.0.0" and .patch_month=="2026-08" and
    .console_bytes==2097152 and (.slot=="a" or .slot=="b") and
    (.installed_image|test("^[0-9a-f]{64}$"))' before.json >/dev/null
# Re-run both diskless cases and validate the embedded CPIO from this Image.
bash "$here/android17-penguin-ram.sh" "$base" tested
unpack_bootimg --boot_img tested/VM-ONLY-ram.img --out tested/read >tested/header
cmp tested/read/kernel Image
# Match the installed Uke v4 transport metadata. No Android SPL assertion.
mkbootimg --header_version 4 --kernel Image --os_version 17.0.0 --os_patch_level 2026-08-01 \
    --output result/ram-probe.img
unpack_bootimg --boot_img result/ram-probe.img --out read >result/header.txt
grep -Fxq 'os version: 17.0.0' result/header.txt
grep -Fxq 'os patch level: 2026-08' result/header.txt
cmp read/kernel Image
# The packed 32-bit OS word is the only permitted change vs the VM header.
cmp -n 16 tested/VM-ONLY-ram.img result/ram-probe.img
cmp -i 20 tested/VM-ONLY-ram.img result/ram-probe.img
bash "$here/android17-penguin-ram-transport.sh" result/ram-probe.img \
    "$(sha256sum <result/ram-probe.img|cut -d' ' -f1)" >result/transport.txt
cp tested/{tag,contents.txt} result/
jq -n --arg image "$2" --arg receipt "$4" --arg vm "$(sha256sum <tested/VM-ONLY-ram.img|cut -d' ' -f1)" \
    '{role:"penguin-ram-probe",kernel_sha256:$image,reference_sha256:$receipt,
      vm_image_sha256:$vm,flash_targets:[],signed:false}' >result/probe.json
(cd result;sha256sum ram-probe.img header.txt tag contents.txt transport.txt probe.json >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
echo 'PASS temporary v4 wrapper and isolated Fastboot client. Device boot untested.'
