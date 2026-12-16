#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# API 37 init in an isolated guest. Never attach host devices.
set -Eeuo pipefail
export LC_ALL=C
umask 077
mode=--blank
development=
bootctl_test=0
ufs_test=0
data_test=0
graphics_test=0
tee_overlay=
minigbm=
composer_test=0
if [[ ${1:-} == --local-composer ]]; then
    composer_test=1
    set -- --local-minigbm "${@:2}"
fi
if [[ ${1:-} == --local-minigbm ]]; then
    [[ $# == 12 ]] || exit 2
    minigbm=$(realpath -e -- "$4")
    set -- --local-data "$2" "$3" "${@:5}"
fi
if [[ ${1:-} == --local-native ]]; then
    graphics_test=1
    set -- --local-qtee "${@:2}"
fi
if [[ ${1:-} == --local-graphics ]]; then
    graphics_test=1
    set -- --local-data "${@:2}"
fi
if [[ ${1:-} == --local-qtee ]]; then
    [[ $# == 12 ]] || exit 2
    tee_overlay=$(realpath -e -- "$4")
    [[ -d $tee_overlay ]]
    set -- --local-data "$2" "$3" "${@:5}"
fi
sector=512
case ${1:-} in
    --signed|--system|--policy|--services) mode=$1; shift;;
    --local-services|--local-bootctl|--local-ufs|--local-data)
        [[ $# == 11 ]] || exit 2
        if [[ $1 != --local-services ]]; then bootctl_test=1; fi
        if [[ $1 == --local-ufs || $1 == --local-data ]]; then ufs_test=1; sector=4096; fi
        if [[ $1 == --local-data ]]; then data_test=1; fi
        linux_source=$(realpath -e -- "$2")
        development=$(realpath -e -- "$3")
        mode=--services
        shift 3;;
esac
[[ $# == 8 ]] || {
    echo "Usage: $0 [--signed|--system|--policy|--services|--local-{services,bootctl,ufs,data,graphics} LINUX OUTPUT|--local-{qtee,native,minigbm,composer} LINUX OUTPUT OVERLAY] INPUTS LINUX_TREE CORE_ROOT GEN_INIT_CPIO PC_INSPECTOR ARM64_ADAPTER VM_LAUNCHER NEW_LOG_DIR" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
android=$repo/boot/initramfs/android
profile=$android/evolutionx-uke-20260821.json
inputs=$(realpath -e -- "$1")
tree=$(realpath -e -- "$2")
core=$(realpath -e -- "$3")
gen=$(realpath -e -- "$4")
inspector=$(realpath -e -- "$5")
adapter=$(realpath -e -- "$6")
launcher=$(realpath -e -- "$7")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
mkdir -- "$8"
logs=$(realpath -e -- "$8")
release=7.3.8-38-unstable
modules=$core/usr/lib/modules/$release
map=$modules/System.map
image=$modules/vmlinuz
inventory=$core/usr/lib/senemos/kernel-updates/$release/modules.sha256
cert=$core/usr/share/senemos/uke/$release/module-signing.x509
digest() { sha256sum < "$1" |cut -d' ' -f1; }
check() { [[ -f $1 && ! -L $1 && $(digest "$1") == "$2" ]] || { echo "Wrong input: $1" >&2; exit 1; }; }
verify_kernel() {
    check "$image" 349d93cdf7b6dfcbfd8b47648582fc7b25c4677078362a6bfbe6006e568aa5e2
    check "$map" ec891a760642210fe2dc805ed0d9e02b5cdf0cf044ece319713cc65804ec2038
    check "$modules/config" 15167b6c54f421c4a3a625d044e44e96a047e9d7fb4e2e49fdca8ee5f7f12ae4
    check "$inventory" d897214586bcab971314a8b42ced5d7df17db4544bc02cf165d299d46a4d700e
    check "$cert" 573b6797f0ab4772de7546e32acb4c33160e5871e55e4d2186dac096f3ad5999
}
verify_kernel
check "$profile" 738addf429fa5d86d20f17f867cddde241f3c4395a2f1f3d8ee14fb94059afb2
[[ $(stat -f -c %T /dev/shm) == tmpfs && $(df --output=avail -B1 /dev/shm |tail -1) -gt 536870912 ]]
work=$(mktemp -d /dev/shm/uke-init-vm.XXXXXXXX)
pid=
stop() {
    if [[ -n $pid ]]; then
        kill "$pid" 2>/dev/null || :
        wait "$pid" 2>/dev/null || :
        pid=
    fi
}
cleanup() { stop; find "$work" -depth -delete; }
trap cleanup EXIT
cd "$work"
export TMPDIR=$work
if [[ $mode != --blank ]]; then
    [[ $(df --output=avail -B1 . |tail -1) -gt 4294967296 ]]
    source "$repo/tests/boot-dispatch/android17-avb-vm.sh"
fi
# Production AVB admission is not exercised in this guest. Require the
# independent offline inspection before accepting that exact initramfs.
bash "$android/prepare-android17-fragment.sh" --inspect "$profile" "$(digest "$profile")" "$inputs" \
    "$tree" "$core" "$release" "$gen" "$inspector" "$adapter" "$work/receipt"
receipt=$work/receipt/android-ramdisk.json
jq -e '.android_api==37 and .evidence_class=="inspection" and .avb_root_flags==3 and
    .avb_system_flags==0 and (.first_stage_module_names|length==35)' "$receipt" >/dev/null
bash "$android/prepare-first-stage.sh" generic-init-boot "$inspector" "$inputs/init_boot.img" \
    "$(jq -er .init_boot_sha256 "$receipt")" "$work/generic"
bash "$android/android17-storage.sh" first-stage "$profile" "$(digest "$profile")" "$inputs" "$work/early"
bash "$android/prepare-first-stage-modules.sh" "$tree" "$tree/native-profile/tests/kernel-module-signatures-contract.sh" \
    "$modules" "$inventory" "$cert" "$receipt" "$android/uke-android17.modules" "$work/modules"
bash "$android/assemble-first-stage.sh" "$gen" "$inspector" "$work/generic/first-stage.cpio.gz" \
    "$(jq -er .payload_sha256 generic/android-ramdisk.json)" "$work/early/first_stage_ramdisk/fstab.qcom" \
    "$(jq -er .fstab_sha256 "$receipt")" "$work/modules" "$release" "$work/android"
payload=android/first-stage.cpio.gz
check "$payload" "$(jq -er .payload_sha256 "$receipt")"
check "$payload" 168bce59e523530fb55724cacfde1cc74aaa894f7c97033921aab8a4b2c6737d
# Only the VM's in-memory copy receives the test archive. The release
# kernel has a fixed rdinit path and ignores external ramdisk contents.
cp -- "$launcher" launcher
cat > list <<'LIST'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /usr 0755 0 0
dir /usr/lib 0755 0 0
dir /usr/lib/systemd 0755 0 0
file /usr/lib/systemd/systemd launcher 0755 0 0
LIST
"$gen" -t 0 list | gzip -n -9 > bootstrap.gz
prepare_release_guest() {
    cat "$payload" bootstrap.gz > ramdisk
    symbol() { awk -v sym="$1" '$3==sym {print "0x"$1}' "$map"; }
    base=$(symbol _text)
    start=$(symbol __initramfs_start)
    size_at=$(symbol __initramfs_size)
    offset=$((start-base))
    length=$(od -An -tu8 -j "$((size_at-base))" -N8 "$image" |tr -d ' ')
    end=$((offset+length))
    (( offset > 0 && length > $(stat -c%s ramdisk) && end <= size_at-base && size_at-base-end < 8 ))
    truncate -s "$length" ramdisk
    cp -- "$image" guest
    dd if=ramdisk of=guest bs=1M seek="$offset" oflag=seek_bytes conv=notrunc status=none
    cmp -n "$offset" "$image" guest
    cmp -i "$end" "$image" guest
    sha256sum "$payload" guest launcher > hashes
}
if [[ -n $development ]]; then
    source "$repo/tests/boot-dispatch/android17-local-vm.sh"
    prepare_local_guest
else
    prepare_release_guest
fi
logical=(system system_ext system_dlkm vendor vendor_dlkm product odm)

# Generate a fresh disk with F2FS metadata. The ROM tests import
# the pinned system image. The other logical filesystems are fixtures.
make_logical_disk() {
    local part size start file disk_file super_mb=64
    local -a lp=() parts=(metadata super)
    local -a layout=(boot_a dtbo_a init_boot_a metadata)
    if (( bootctl_test )); then layout+=(misc); fi
    layout+=(recovery_a super vbmeta_a vbmeta_system_a vendor_boot_a)
    if [[ $mode == --signed ]]; then super_mb=128; fi
    if [[ $mode == --system || $mode == --policy || $mode == --services ]]; then super_mb=1024; fi
    truncate -s "$((super_mb+128+data_test*512))M" logical.raw
    if (( ufs_test )); then
        # Reflect the Uke split between logical units 0 and 4.
        layout=(metadata misc super vbmeta_system_a)
        if (( data_test )); then layout+=(userdata); fi
        truncate -s 64M boot.raw
        {
            echo 'label: gpt'
            for part in boot_a boot_b dtbo_a init_boot_a recovery_a vendor_boot_a vbmeta_a; do
                printf 'size=4M, name="%s"\n' "$part"
            done
        } | sfdisk -q --sector-size "$sector" --no-reread --no-tell-kernel boot.raw
        sfdisk --sector-size "$sector" -J boot.raw > boot.raw.table
    fi
    {
        echo 'label: gpt'
        for part in "${layout[@]}"; do
            case $part in metadata) size=64;; super) size=$super_mb;; userdata) size=512;; *) size=4;; esac
            printf 'size=%sM, name="%s"\n' "$size" "$part"
        done
    } | sfdisk -q --sector-size "$sector" --no-reread --no-tell-kernel logical.raw
    sfdisk --sector-size "$sector" -J logical.raw > logical.raw.table
    truncate -s 64M metadata.test
    mkfs.f2fs -q -f metadata.test
    if [[ $mode == --blank ]]; then
        for part in "${logical[@]}"; do lp+=(-p "${part}_a:readonly:4194304"); done
        lpmake -F --virtual-ab -d 67108864 -m 65536 -s 3 "${lp[@]}" -o super.test
    else
        make_vm_chain
        parts+=(vbmeta_a vbmeta_system_a)
    fi
    for part in "${parts[@]}"; do
        case $part in
            metadata) file=metadata.test; size=64;;
            super) file=super.test; size=$super_mb;;
            *) file=${part%_a}.img; size=4; truncate -s 4M "$file";;
        esac
        disk_file=logical.raw
        if [[ $ufs_test == 1 && $part == vbmeta_a ]]; then disk_file=boot.raw; fi
        start=$(jq -er --arg p "$part" --argjson unit "$sector" --argjson n "$((size*1048576/sector))" '.partitiontable|select(.sectorsize==$unit)|.partitions[]|
            select(.name==$p and .size==$n)|.start' "$disk_file.table")
        [[ $(stat -c%s "$file") == "$((size*1048576))" ]]
        dd if="$file" of="$disk_file" bs=1M seek=$((start*sector)) oflag=seek_bytes conv=notrunc,sparse status=none
        unlink "$file"
    done
    sha256sum logical.raw > disk.sha256
    if (( ufs_test )); then sha256sum boot.raw >> disk.sha256; fi
}

guest_test() {
    local name=$1 slot=$2 missing=$3 log=$logs/$1.log
    local -a disk=()
    cat > args <<CONFIG
uke.vm_test = "isolated-android17"
kernel.printk.devkmsg = "on"
androidboot.hardware = "qcom"
androidboot.slot_suffix = "_$slot"
androidboot.fstab_suffix = "qcom"
CONFIG
    if [[ $name == logical || $name == signed || $name == mismatch || $name == split-uuid ]]; then
        local controller
        if (( !ufs_test )); then
            controller=$(sed -nE 's@^vm-init: virtual disk \.\./\.\./devices/platform/([a-f0-9]+\.virtio_mmio)/virtio[0-9]+/block/vda.*@\1@p' "$logs/missing-super.log")
            [[ $controller =~ ^[a-f0-9]+\.virtio_mmio$ ]]
        fi
        if [[ $name == split-uuid || ($ufs_test == 0 && $name != mismatch) ]]; then make_logical_disk; fi
        if [[ $mode != --blank ]]; then vm_avb_args "$name"; fi
        disk=(-drive if=none,id=empty,format=raw,snapshot=on,file=logical.raw)
        if (( ufs_test )); then
            if [[ $name == split-uuid ]]; then
                local boot_uuid
                boot_uuid=$(sfdisk --sector-size "$sector" --part-uuid boot.raw 1)
                printf 'androidboot.boot_part_uuid = "%s"\n' "${boot_uuid,,}" >> args
            else
                controller=$(sed -nE 's@^.*init: Boot device ([a-f0-9]+\.pcie)/pci[^ ]+:4 found via partition UUID.*@\1@p' "$logs/split-uuid.log")
                [[ $controller =~ ^[a-f0-9]+\.pcie$ ]]
                printf 'androidboot.boot_devices = "%s"\n' "$controller" >> args
            fi
            printf 'androidboot.bootdevice = "qemu.ufshc"\n' >> args
            disk+=(-drive if=none,id=boot,format=raw,snapshot=on,file=boot.raw
                   -device ufs,id=ufs0,serial=vm-test -device ufs-lu,bus=ufs0,drive=empty,lun=0
                   -device ufs-lu,bus=ufs0,drive=boot,lun=4)
        else
            printf 'androidboot.boot_devices = "%s"\n' "$controller" >> args
            disk+=(-device virtio-blk-device,drive=empty)
        fi
    elif [[ $name != diskless ]]; then
        local part uuid
        truncate -s 96M synthetic.raw
        {
            echo 'label: gpt'
            for part in boot dtbo init_boot metadata recovery vbmeta vbmeta_system vendor_boot; do
                if [[ $part != metadata ]]; then part+=_$slot; fi
                printf 'size=4M, name="%s"\n' "$part"
            done
        } | sfdisk -q --no-reread --no-tell-kernel synthetic.raw
        uuid=$(sfdisk --part-uuid synthetic.raw 1)
        printf 'androidboot.boot_part_uuid = "%s"\n' "${uuid,,}" >> args
        sha256sum synthetic.raw > disk.sha256
        disk=(-drive if=none,id=empty,format=raw,readonly=on,file=synthetic.raw -device virtio-blk-device,drive=empty)
    fi
    if [[ -n $development ]]; then cp ramdisk config; else : > config; fi
    bootconfig -a args config >/dev/null
    (ulimit -f 4096; export TMPDIR="$work"; exec timeout -k 3 65 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1536M -accel tcg \
        -nodefaults -nic none -no-reboot -display none -monitor none -serial stdio \
        -kernel guest -initrd config "${disk[@]}") > "$log" 2>&1 &
    pid=$!
    for ((n=0; n<600; n++)); do
        if grep -q 'end Kernel panic' "$log"; then break; fi
        if [[ $name == signed && $mode == --policy ]] && grep -Fq 'init: init second stage started!' "$log"; then break; fi
        if [[ $name == signed && $mode == --services ]]; then
            if (( graphics_test )) || [[ -n $minigbm ]]; then
                if grep -Eq 'InitFatalReboot|prepareCheckpoint.*exited with status' "$log"; then break; fi
                if [[ $(grep -Fc 'Waited one second for android.security.maintenance' "$log") -ge 8 ]]; then break; fi
            elif (( data_test )); then
                grep -Eq 'Waited one second for android.security.maintenance|InitFatalReboot|prepareCheckpoint.*exited with status' "$log" && break
            elif (( bootctl_test )); then
                grep -Eq 'prepareCheckpoint.*exited with status|InitFatalReboot|bootcontrol_init\(\)' "$log" && break
            else
                grep -Eq 'vold:s0\) Found android.hardware.boot.IBootControl/default in device VINTF manifest|InitFatalReboot' "$log" && break
            fi
        fi
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
    done
    stop
    if [[ $name != diskless ]]; then sha256sum -c disk.sha256; fi
    sha256sum --quiet -c hashes
    tr -d '\r' < "$log" > normalized
    grep -Fxq "vm-init: kernel $release, executing /init as PID 1" normalized
    grep -Fq 'init: init first stage started!' normalized
    grep -Fq "init: Release specific kernel module dir $release found" normalized
    grep -Fq "init: Loaded 35 modules from /lib/modules/$release" normalized
    sed -n 's@^.*init: Loaded kernel module /lib/modules/[^/]*/\(kernel/.*\.ko\)$@\1.zst@p' normalized | sort > loaded
    grep '^kernel/' "$android/uke-android17.modules" | sort | cmp - loaded
    if [[ $name != signed || $mode == --signed ]]; then
        grep -Fq "PID: 1 Comm: init Not tainted $release" normalized
        grep -Fq 'end Kernel panic - not syncing: Attempted to kill init! exitcode=0x00007f00' normalized
    fi
    if [[ $name == logical || $name == signed || $name == mismatch ]]; then
        grep -Fq 'target=/metadata,type=f2fs)=0: Success' normalized
        for part in "${logical[@]}"; do
            grep -Fq "Created logical partition ${part}_a on device /dev/block/dm-" normalized
        done
        if [[ $name == signed ]]; then
            check_vm_mounts
            return
        fi
        grep -Fq "Failed to setup verity for '/system'" normalized
        grep -Fq 'Failed to mount /system' normalized
        if grep -Fq "Switching root to '/system'" normalized; then return 1; fi
        if [[ $name == logical ]]; then
            grep -Fq 'avb_slot_verify failed' normalized
            echo 'logical: F2FS metadata mounted, seven logical devices created, blank AVB rejected'
        else
            grep -Fq 'vbmeta digest mismatch' normalized
            echo 'mismatch: Android init rejected a stale boot digest on the same disk'
        fi
    else
        [[ $(sed -n 's/^.*partition(s) not found after polling timeout: //p' normalized) == "$missing" ]]
        grep -Fq 'init: Failed to create devices required for first stage mount' normalized
        printf '%s: Android init PID 1 stopped as expected, missing %s\n' "$name" "$missing"
    fi
}
guest_test diskless a 'boot_a, dtbo_a, init_boot_a, metadata, recovery_a, super, vbmeta_a, vbmeta_system_a, vendor_boot_a'
guest_test missing-super b super
if [[ $mode == --blank ]]; then
    guest_test logical a ''
else
    if (( ufs_test )); then guest_test split-uuid a 'metadata, super, vbmeta_system_a'; fi
    guest_test signed a ''
    guest_test mismatch a ''
fi
verify_kernel
cp hashes "$logs/guest-digests"
