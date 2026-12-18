#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only negative test invoked by android17-penguin-shared-sign.sh --guest.
# A virtual xHCI device cannot supply the OEM ABL handoff or wrapped keys.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 11 && $EUID != 0 && $(uname -m) == x86_64 && $3 =~ ^[ab]$ ]] || exit 2
here=$(dirname "$(realpath -e "$0")")
# shellcheck disable=SC1091
source "$here/android17-penguin-guest-lib.sh"
super=$(realpath -e "$1")
slot=$3
v4=$(realpath -e "$4")
recovery=$(realpath -e "$5")
signed=$(realpath -e "$7")
disk=$(realpath -e "$9")
logs=$(realpath -m "${11}")
qemu=$(realpath -e "${QEMU_SYSTEM_AARCH64:?Set the isolated xHCI emulator}")
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
for pin in "$2" "$6" "$8" "${10}" "${QEMU_SHA256:?Pin the isolated emulator}";do
    [[ $pin =~ ^[0-9a-f]{64}$ ]]
done
[[ -f $disk && ! -w $disk && $(stat -c%s "$disk") == 21474836480 &&
    $(digest "$qemu") == "$QEMU_SHA256" && $(digest "$signed/request.txt") == "$8" &&
    $(digest "$super/SHA256SUMS") == "$2" && $(digest "$recovery/SHA256SUMS") == "$6" ]]
review=$signed/request.txt
grep -Fxq "slot=$slot" "$review"
grep -Fxq "$2  super.sha256" "$review"
grep -Fxq "$6  recovery.sha256" "$review"
vpin=$(digest "$v4/SHA256SUMS")
grep -Fxq "$vpin  v4.sha256" "$review"
for dir in "$super" "$v4" "$recovery" "$signed";do
    (cd "$dir";sha256sum --strict --quiet -c SHA256SUMS)
done
bash "$here/../../boot/android17/penguin/shared-layout.sh" "$super/shared-super.json" \
    "$super/layout.txt" "$super/logical.sha256" "$slot"
release=$(jq -er 'select(.proof_only and .flash_targets==[])|.release_id' "$v4/shared-v4.json")
jq -e --arg slot "$slot" --arg pin "$vpin" --arg release "$release" \
    --arg boot "$(digest "$v4/boot.img")" --arg child "$(digest "$signed/vbmeta_system.img")" '
    .proof_only==true and .flash_targets==[] and .expanded_bytes==11274289152 and
    ([.slots[]|select(.slot==$slot and .v4_pin==$pin and .release_id==$release and
        .boot_sha256==$boot and .vbmeta_system_sha256==$child)]|length)==1' \
    "$super/shared-super.json" >/dev/null
grep -Fxq "$(digest "$signed/vbmeta_system.img")  vbmeta_system.img" "$review"
grep -Fxq "$(digest "$recovery/recovery.prefix")  recovery.img" "$review"
mkdir -m700 "$logs"
work=$(mktemp -d "$logs/work.XXXXXXXX")
guest=
cleanup(){
    if [[ -n $guest ]];then kill "$guest" 2>/dev/null || :;wait "$guest" || :;fi
    find "$work" -depth -delete
}
trap cleanup EXIT
cd "$work"
export TMPDIR=$work
(( $(df -B1 --output=avail .|tail -1)>64*1024*1024*1024 ))
awk '/^MemAvailable:/{ok=$2>5*1024*1024}END{exit !ok}' /proc/meminfo
shared_machine
shared_disk "$slot" "${10}"
put(){
    local start bytes
    start=$((4096*$(part "$1" start)))
    bytes=$(stat -c%s "$2")
    (( bytes>0 && bytes<=4096*$(part "$1" size) ))
    dd if="$2" of=guest.raw bs=4M seek="$start" oflag=seek_bytes conv=notrunc,sparse status=none
    cmp -n "$bytes" -i "$start:0" guest.raw "$2"
    echo "Read back $1 ($bytes bytes)"
}
simg2img "$super/super.img" expanded
[[ $(stat -c%s expanded) == 11274289152 ]]
put super expanded
unlink expanded
truncate -s 64M metadata
mkfs.f2fs -q -f metadata
put metadata metadata
for name in boot dtbo init_boot vendor_boot;do put "${name}_$slot" "$v4/$name.img";done
for name in vbmeta vbmeta_system;do put "${name}_$slot" "$signed/$name.img";done
put "recovery_$slot" "$recovery/recovery.prefix"
chmod 400 guest.raw
unpack_bootimg --boot_img "$v4/boot.img" --out boot >boot.header
unpack_bootimg --boot_img "$v4/vendor_boot.img" --out vendor >vendor.header
[[ -s boot/kernel && ! -s boot/ramdisk ]]
if [[ -n ${UKE_PREPARED_LINUX:-} || -n ${UKE_FIXTURE_DISPATCHER:-} ]];then
    bash "$here/android17-penguin-shared-bootargs.sh" "${UKE_PREPARED_LINUX:?}" boot/kernel \
        "$slot" "$signed" "${UKE_FIXTURE_DISPATCHER:?}"
fi
cat >args <<ARGS
kernel.printk.devkmsg = "on"
kernel.printk.ignore_loglevel = "1"
kernel.rd.systemd.log_target = "console"
kernel.rd.systemd.log_level = "info"
kernel.rd.systemd.show_status = "yes"
androidboot.slot_suffix = "_$slot"
androidboot.force_normal_boot = "1"
androidboot.boot_devices = "soc/1d84000.ufshc"
androidboot.bootdevice = "1d84000.ufshc"
androidboot.verifiedbootstate = "orange"
androidboot.veritymode = "enforcing"
androidboot.flash.locked = "0"
kernel.tp_printk = 1
kernel.trace_event = "sched:sched_process_exec"
kernel.systemd.journald.forward_to_console = "yes"
kernel.systemd.journald.max_level_console = "info"
kernel.systemd.log_target = "console"
kernel.systemd.log_level = "info"
ARGS
# shellcheck disable=SC1091
source "$here/../../boot/image/avb-structure.sh"
uke_avb_structure "$signed/vbmeta.img" >handoff
uke_avb_structure "$signed/vbmeta_system.img" >>handoff
{
    cat vendor/bootconfig
    echo 'androidboot.vbmeta.device_state = "unlocked"'
    echo 'androidboot.fstab_suffix = "qcom"'
    echo 'kernel.rd.driver.pre = "qcom_ice"'
    echo 'androidboot.vbmeta.hash_alg = "sha256"'
    printf 'androidboot.vbmeta.size = "%s"\nandroidboot.vbmeta.digest = "%s"\n' \
        "$(stat -c%s handoff)" "$(digest handoff)"
} >>args
if grep -q 'senemos.android_handoff' args;then exit 1;fi
touch cfg
bootconfig -a args cfg >/dev/null
timeout -k 4 210 "$qemu" -machine "$machine" "${options[@]}" -dtb host.dtb \
    -kernel boot/kernel -initrd cfg -append "bootconfig console=ttyAMA0 androidboot.slot_suffix=_$slot senemos.root=linux" \
    -drive if=none,id=os,format=raw,file=guest.raw,snapshot=on \
    -device usb-storage,drive=os,logical_block_size=4096,physical_block_size=4096 \
    -object rng-random,filename=/dev/urandom,id=entropy -device virtio-rng-pci,rng=entropy >console 2>&1 &
guest=$!
while kill -0 "$guest" 2>/dev/null;do
    (( $(stat -c%s console)<12582912 ))
    if grep -aqE 'Kernel panic|Entering emergency mode|I/O error|Startup finished in |init: init second stage started!' console;then break;fi
    sleep 2
done
kill "$guest" 2>/dev/null || :
wait "$guest" || :
guest=
stat -c '%d:%i:%s:%y:%z' "$disk"|cmp - before
sed -n -E 's/^.*sched_process_exec: filename=\/usr\/libexec\/(uke-[a-z-]+) pid=.*/\1/p' console >"$logs/route"
check_route "$logs/route"
grep -aFq "Linux version $release " console
grep -aFq 'uke-boot-dispatch: the running Senemos kernel did not admit the Android boot properties' console
grep -aFq 'EXT4-fs (sda21): mounted filesystem' console
grep -aFq 'Startup finished in ' console
if grep -aqE 'Kernel panic|Entering emergency mode|I/O error|EXT4-fs \(sda22\)|init: init second stage started!|senemos.android_handoff=valid' console;then exit 1;fi
sha256sum boot/kernel cfg state host.dtb console >"$logs/digests"
printf '%s\n' "$2" "$6" "$8" "${10}" "$QEMU_SHA256" >"$logs/pins"
echo "PASS slot $slot populated shared disk, missing OEM handoff rejected and Fedora startup complete"
