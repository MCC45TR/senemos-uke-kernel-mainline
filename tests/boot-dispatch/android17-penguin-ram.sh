#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline check only. QEMU boots the kernel read back from a v4 container.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $EUID != 0 ]] || { echo "Usage: $0 RAM_BUILD NEW_RESULTS" >&2;exit 2; }
base=$(realpath -e "$1")
out=$(realpath -m "$2")
[[ ! -e $out && ! -L $out ]]
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
cd "$base"
sha256sum --strict --quiet -c inputs.sha256
tag=$(<tag)
[[ $tag =~ ^[a-f0-9]{16}$ ]]
cd senemos-son
sha256sum --strict --quiet -c SHA256SUMS
[[ $(<kernel.release) == 7.3.9-uke-local ]]
cmd='console=tty0 console=ttyAMA0,115200n8 panic=10 rdinit=/init'
grep -Fxq "CONFIG_CMDLINE=\"$cmd\"" config
grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' config
for option in CMDLINE_FORCE INITRAMFS_FORCE QCOM_UKE_ABL_DT QCOMTEE MODULE_SIG_FORCE \
              PSTORE_RAM PSTORE_CONSOLE DEVTMPFS SYSFS SECURITY_SELINUX;do
    grep -Fxq "CONFIG_$option=y" config || { echo "Missing $option" >&2;exit 1; }
done
if grep -E '^CONFIG_(BOOT_CONFIG|QCOM_UKE_FEDORA_ROOT_SELECTOR|SCSI_UFS_QCOM|BLK_DEV_SD|MMC_BLOCK|VIRTIO_BLK|BLK_DEV_NVME)=' config;then
    echo 'Unexpected boot or storage capability' >&2
    exit 1
fi
mkdir -m700 "$out"
work=$(mktemp -d "$out/work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
# Same zero OS fields as the standalone v4 builder. No AVB, no flash package.
mkbootimg --header_version 4 --kernel Image --output "$work/ram.img"
[[ $(stat -c%s "$work/ram.img") -lt 100663296 ]]
unpack_bootimg --boot_img "$work/ram.img" --out "$work/read" >"$out/header.txt"
grep -Fxq 'boot image header version: 4' "$out/header.txt"
grep -Fxq 'ramdisk size: 0' "$out/header.txt"
grep -Eq '^command line args: *$' "$out/header.txt"
cmp Image "$work/read/kernel"
cd "$work"
# Inspect the newc archive from the Image itself, not the input manifest.
offset=$(grep -aob '070701000002D1000041ED' read/kernel |cut -d: -f1)
[[ $offset =~ ^[0-9]+$ ]]
dd if=read/kernel bs=1 skip="$offset" count=16384 status=none >embedded
cpio -it --quiet <embedded >"$out/contents.txt"
diff -u <(printf '%s\n' dev dev/console sys init) "$out/contents.txt"
cpio -i --to-stdout --quiet init <embedded >read/init
cmp "$base/init" read/init
# A malformed replacement /init and unrelated bootargs must both be ignored.
mkdir decoy
echo invalid >decoy/init
chmod 700 decoy/init
(cd decoy;printf 'init\n' |cpio -o --quiet -H newc) >external.cpio
opts=(-cpu max -smp 2 -m 1536M -accel tcg -no-reboot -nodefaults -display none
      -monitor none -serial stdio -nic none)
timeout 10 "$qemu" -machine virt,gic-version=3,dumpdtb=test.dtb "${opts[@]}"
fdtput -t s test.dtb / compatible xiaomi,uke qcom,sm7675 qcom,cliffs linux,dummy-virt
exercise(){
    local name=$1 expected=$2 log=$out/$1.log
    shift 2
    # Keep host command tracing and QEMU diagnostics out of the guest console.
    (ulimit -f 4096
     timeout -k 3 55 "$qemu" -machine virt,gic-version=3 "${opts[@]}" -kernel read/kernel \
        -append 'rdinit=/decoy init=/decoy root=/dev/INVALID' "$@") >"$log"
    tr -d '\r' <"$log" >clean
    grep -Fq "Kernel command line: $cmd" clean
    if grep -Eq 'Kernel panic|/decoy|/dev/INVALID|Oops:|BUG:|WARNING: CPU:|QTEE_VERSION_OK' clean;then exit 1;fi
    sed -n -E 's/^.*(UKE_RAM_[^ ]+ .*)$/\1/p;s/^.*reboot: Restarting system$/restart/p' clean >events
    printf 'UKE_RAM_%s START\nUKE_RAM_%s %s\nUKE_RAM_%s RESTART\nrestart\n' \
        "$tag" "$tag" "$expected" "$tag" |diff -u - events
    echo "PASS $name $expected and restart"
}
exercise virt WRONG_BOARD
exercise missing-provider NO_TEE -dtb test.dtb -initrd external.cpio
mv ram.img "$out/VM-ONLY-ram.img"
cd "$out"
cp "$base/tag" .
sha256sum VM-ONLY-ram.img tag header.txt contents.txt virt.log missing-provider.log >SHA256SUMS
