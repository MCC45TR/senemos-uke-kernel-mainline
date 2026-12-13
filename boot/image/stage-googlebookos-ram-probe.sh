#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

[[ ( $# == 3 || $# == 4 ) && -d $1 && -s $2 && ! -e $3 && ! -L $3 ]] || {
    printf 'Usage: %s VERIFIED_KERNEL_EXPORT VERIFIED_STATIC_ARM64_BUSYBOX NEW_OUTPUT_DIR [FEDORA_ADSP_MANIFEST]\n' "${0##*/}" >&2
    exit 64
}
artifact=$(realpath -e -- "$1")
busybox=$(realpath -e -- "$2")
output=$(realpath -m -- "$3")
source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d -- "${output%/*}/gbos-ramdisk.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT

readelf -h "$busybox" > "$work/busybox.header"
readelf -l "$busybox" > "$work/busybox.segments"
grep -Eq 'Machine: +AArch64$' "$work/busybox.header"
if grep -q 'Requesting program interpreter' "$work/busybox.segments"; then
    printf 'The RAM probe needs BusyBox without a dynamic interpreter\n' >&2
    exit 1
fi

cat > "$work/usb-modules.list" <<'MODULES'
qcom_glink_smem
pmic_glink
ucsi_glink
wcd939x_uke_typec
phy_qcom_eusb2_repeater
phy_qcom_qmp_combo
phy_qcom_snps_femto_v2
dwc3_qcom
libcomposite
usb_f_acm
MODULES
if [[ $# == 4 ]]; then
    [[ -s $4 && ! -L $4 ]]
    awk 'NF != 3 || length($1) != 64 || $1 ~ /[^[:xdigit:]]/ ||
         $2 !~ /^[1-9][0-9]{0,7}$/ || $3 !~ /^adsp(_dtb)?\.(mdt|b[0-9][0-9])$/ || seen[$3]++ {bad=1}
         {bytes += $2} END {exit (bad || NR != 56 || bytes != 25829350)}' "$4"
    # The UFS PHY is a device-tree supplier without a module symbol dependency.
    printf '%s\n' phy_qcom_qmp_ufs ufs_qcom vfat qcom_q6v5_pas >> "$work/usb-modules.list"
fi
bash "$source_dir/stage-googlebookos-modules.sh" "$artifact" "$work/usb-modules.list" "$work/usb"
mkdir -p "$work/root/gbos/modules" "$work/root/dev" "$work/root/proc" "$work/root/sys" "$work/result"
install -m755 "$busybox" "$work/root/gbos/busybox"
install -m755 "$source_dir/googlebookos-ram-probe-init.sh" "$work/root/gbos/init"
if [[ $# == 4 ]]; then
    install -m755 "$source_dir/googlebookos-ram-probe-adsp.sh" "$work/root/gbos/stage-adsp"
    install -m644 "$4" "$work/root/gbos/adsp.sha256"
fi
install -m644 "$work/usb/lib/modules/"*.ko "$work/usb/lib/modules/modules.load" "$work/root/gbos/modules/"
ln -s gbos/init "$work/root/init"
(
    cd "$work/root"
    find . -exec touch -h -d @0 -- {} +
    find . -print0 | sort -z | cpio --quiet -o -0 -H newc --owner=0:0 --reproducible
) | gzip -n > "$work/result/probe-ramdisk.cpio.gz"
cp "$work/root/gbos/modules/modules.load" "$work/result/modules.load"
mv -nT -- "$work/result" "$output"
[[ ! -d $work/result ]]
