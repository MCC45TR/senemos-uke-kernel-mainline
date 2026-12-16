#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# ARM64 VM only. Test the actual PenguinOS init against signed scratch
# filesystems. No physical block device, persistent key or network.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 7 ]] || { echo "Usage: $0 DEV MODULES INIT FSTAB INSPECTOR LAUNCHER NEW_LOG_DIR" >&2; exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
dev=$(realpath -e "$1")
modules=$(realpath -e "$2")
init=$(realpath -e "$3")
fstab=$(realpath -e "$4")
inspector=$(realpath -e "$5")
launcher=$(realpath -e "$6")
mkdir "$7"
logs=$(realpath -e "$7")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
[[ $(stat -f -c %T /dev/shm) == tmpfs && $(df --output=avail -B1 /dev/shm|tail -1) -gt 1073741824 ]]
work=$(mktemp -d /dev/shm/uke-init-vm.XXXXXXXX)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export TMPDIR=$work
release=$(<"$dev/kernel.release")
[[ $release == 7.3.9-uke-local ]]
(cd "$dev";sha256sum --strict --quiet -c SHA256SUMS)
(cd "$modules";sha256sum --strict --quiet -c SHA256SUMS)
grep -Fxq "release=$release" "$modules/senemos.txt"
grep '  Image$' "$modules/senemos.txt" | (cd "$dev";sha256sum --strict -c -)
file "$init" |grep -q 'ARM aarch64.*statically linked.*Android 37'
sha256sum "$init" "$launcher" "$inspector" "$fstab" "$dev/Image" > "$logs/inputs"
mkdir -p guest/{sbin,dev,proc,sys,run,tmp,mnt,debug_ramdisk,second_stage_resources,first_stage_ramdisk,metadata}
cp -r "$modules/first_stage_ramdisk/lib" guest/
install -m755 "$launcher" guest/sbin/init
install -m755 "$init" guest/init
install -m644 "$fstab" guest/first_stage_ramdisk/fstab.qcom
ln -s guest early
mode=--signed
minigbm= tee_overlay= graphics_test=0
super_mb=128
logical=(system system_ext system_dlkm vendor vendor_dlkm product odm)
source "$repo/tests/boot-dispatch/android17-avb-vm.sh"
make_vm_chain
truncate -s 64M metadata.test
mkfs.f2fs -q -f metadata.test
truncate -s 352M boot.raw
{
    echo 'label: gpt'
    echo 'start=2048, size=196608, type=L, name=linux'
    for part in boot_a dtbo_a init_boot_a metadata recovery_a vbmeta_a vbmeta_system_a vendor_boot_a super;do
        case $part in metadata) size=64;; super) size=$super_mb;; *) size=4;; esac
        echo "size=${size}M, name=$part"
    done
} | sfdisk -q --no-reread --no-tell-kernel boot.raw
mkfs.ext4 -qF -b4096 -E offset=1048576,no_copy_xattrs -d guest boot.raw 24576
sfdisk -J boot.raw >table
for part in metadata super vbmeta_a vbmeta_system_a;do
    case $part in
        metadata|super) src=$part.test;;
        *) src=${part%_a}.img;;
    esac
    read -r sector count < <(jq -er --arg p "$part" '.partitiontable | select(.sectorsize==512) | .partitions[]|select(.name==$p)|[.start,.size]|@tsv' table)
    (( $(stat -c%s "$src") <= count*512 ))
    dd if="$src" of=boot.raw bs=1M seek="$((sector*512))" oflag=seek_bytes conv=notrunc status=none
done
sha256sum boot.raw >disk.sha256
for test in discover signed mismatch;do
    cat >args <<CONFIG
uke.vm_test = "isolated-android17"
kernel.printk.devkmsg = "on"
androidboot.hardware = "qcom"
androidboot.slot_suffix = "_a"
androidboot.fstab_suffix = "qcom"
CONFIG
    if [[ $test == discover ]];then
        echo 'androidboot.boot_devices = "unmapped"' >>args
    else
        echo "androidboot.boot_devices = \"$controller\"" >>args
        vm_avb_args "$test"
    fi
    : >cfg
    bootconfig -a args cfg >/dev/null
    rc=0
    (ulimit -f 4096;exec timeout -k 3 30 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1536M \
        -accel tcg -no-reboot -nodefaults -display none -monitor none -serial stdio -nic none \
        -kernel "$dev/Image" -initrd cfg -drive if=none,id=os,format=raw,file=boot.raw,snapshot=on \
        -device virtio-blk-device,drive=os) >"$logs/$test.log" 2>&1 || rc=$?
    [[ $rc == 0 || $rc == 124 ]]
    sha256sum --quiet -c disk.sha256
    tr -d '\r' <"$logs/$test.log" >normalized
    grep -Fxq "vm-init: kernel $release, executing /init as PID 1" normalized
    grep -Fq 'init: init first stage started!' normalized
    grep -Fq "init: Loaded 35 modules from /lib/modules/$release" normalized
    sed -n 's@^.*init: Loaded kernel module /lib/modules/[^/]*/\(kernel/.*\.ko\)$@\1.zst@p' normalized | sort >loaded
    grep '^kernel/' "$repo/boot/initramfs/android/uke-android17.modules" | sort | cmp - loaded
    if [[ $test == discover ]]; then
        controller=$(sed -nE 's@^vm-init: virtual disk \.\./\.\./devices/platform/([a-f0-9]+\.virtio_mmio)/virtio[0-9]+/block/vda.*@\1@p' normalized)
        [[ $controller =~ ^[a-f0-9]+\.virtio_mmio$ ]]
        continue
    fi
    grep -Fq 'target=/metadata,type=f2fs)=0: Success' normalized
    for part in "${logical[@]}";do grep -Fq "Created logical partition ${part}_a on device /dev/block/dm-" normalized;done
    if [[ $test == signed ]];then
        if grep -E 'Built verity table: .*check_at_most_once' normalized;then exit 1;fi
        check_vm_mounts
    else
        grep -Fq 'vbmeta digest mismatch' normalized
        grep -Fq "Failed to setup verity for '/system'" normalized
        if grep -Fq "Switching root to '/system'" normalized;then exit 1;fi
        echo 'PASS incorrect AVB digest rejected before switching root'
    fi
done
sha256sum --quiet -c "$logs/inputs"
