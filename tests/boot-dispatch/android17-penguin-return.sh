#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise diskless PID 1, a preserved ramoops region, and the
# signed shared kernel with its own initramfs on a disposable Fedora root.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 8 && $EUID != 0 && $(uname -m) == x86_64 ]] || {
    echo "Usage: $0 RAM_RESULTS RAM_SHA RPMDB CORE_RPM CORE_SHA FEDORA_FIXTURE LINUX_SHA NEW_LOGS" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
ram=$(realpath -e "$1")
db=$(realpath -e "$3")
core=$(realpath -e "$4")
disk=$(realpath -e "$6")
logs=$(realpath -m "$8")
qemu=$(realpath -e "${QEMU_SYSTEM_AARCH64:?Set the isolated xHCI emulator}")
[[ -f $disk && ! -w $disk && $(stat -c%s "$disk") == 21474836480 ]]
[[ $2 =~ ^[a-f0-9]{64}$ && $5 =~ ^[a-f0-9]{64}$ && $7 =~ ^[a-f0-9]{64}$ ]]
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
(( $(df -B1 --output=avail .|tail -1)>48*1024*1024*1024 ))
awk '/^MemAvailable:/{ok=$2>5*1024*1024}END{exit !ok}' /proc/meminfo
# shellcheck disable=SC1091
source "$here/android17-penguin-guest-lib.sh"
shared_machine
cp --reflink=auto "$core" core.rpm
cp --reflink=auto "$ram/VM-ONLY-ram.img" ram.img
printf '%s  core.rpm\n%s  ram.img\n' "$5" "$2" |sha256sum --strict -c -
rpmkeys --dbpath "$db" --checksig --verbose core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
info=$(rpm --dbpath "$db" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}' core.rpm)
[[ $info =~ ^senemos-uke-linux-kernel-mainline-dev-core\ aarch64\ (7\.3\.[0-9]+)\ ([1-9][0-9]*)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-${BASH_REMATCH[2]}-unstable
base=usr/lib/senemos/kernel-updates/$release
rpm2cpio core.rpm |cpio --quiet --no-absolute-filenames -id "./$base/linux.img" \
    "./$base/shared-signing-input/unified-boot-manifest.json"
manifest=$base/shared-signing-input/unified-boot-manifest.json
unpack_bootimg --boot_img "$base/linux.img" --out shared >shared.header
unpack_bootimg --boot_img ram.img --out probe >probe.header
[[ ! -s shared/ramdisk && ! -s probe/ramdisk ]]
jq -e --arg release "$release" --arg image "$(sha256sum <"$base/linux.img"|cut -d' ' -f1)" \
    --arg kernel "$(sha256sum <shared/kernel|cut -d' ' -f1)" '
    .release_id==$release and .boot_profile=="systemd-shared-v1" and
    .android_bootstrap.profile_id=="penguin-uke-senemos" and
    .android_bootstrap.storage_admission=="uke-separate-fedora-v1" and
    .boot.boot_sha256==$image and .boot.kernel_sha256==$kernel' "$manifest" >/dev/null
shared_disk a "$7"
cat >args <<'ARGS'
kernel.printk.devkmsg = "on"
kernel.printk.ignore_loglevel = "1"
kernel.rd.systemd.log_target = "console"
kernel.rd.systemd.log_level = "info"
kernel.rd.systemd.show_status = "yes"
androidboot.hardware = "qcom"
androidboot.slot_suffix = "_a"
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
touch cfg
bootconfig -a args cfg >/dev/null
truncate -s 2G vm.ram
launch=(-machine "$machine,memory-backend=guest" -object "memory-backend-file,id=guest,mem-path=vm.ram,share=on,size=2G"
    "${options[@]}" -dtb host.dtb)
timeout -k 3 90 "$qemu" "${launch[@]}" -kernel probe/kernel >probe.log 2>&1
check(){
    local result
    result=$(bash "$here/android17-penguin-ram-log.sh" "$1" "$ram/tag" "$2") || return 1
    [[ $result == 'Captured RAM startup result NO_TEE and restart request' ]]
}
check --archive probe.log
grep -Fq 'reboot: Restarting system' probe.log
# Stop only this VM after Fedora has archived the previous boot's console.
# Use the writable guest file here to permit offline journal inspection.
timeout -k 3 210 "$qemu" "${launch[@]}" -kernel shared/kernel -initrd cfg \
    -append 'bootconfig console=ttyAMA0 androidboot.slot_suffix=_a senemos.root=linux' \
    -drive if=none,id=os,format=raw,file=guest.raw,cache=writethrough \
    -device usb-storage,drive=os,logical_block_size=4096,physical_block_size=4096 >return.log 2>&1 &
guest=$!
while kill -0 "$guest" 2>/dev/null;do
    (( $(stat -c%s return.log)<8388608 ))
    if grep -aqE 'Kernel panic|Entering emergency mode|I/O error|Startup finished in ' return.log;then break;fi
    sleep 2
done
sleep 6
kill "$guest" 2>/dev/null || :
wait "$guest" || :
guest=
stat -c '%d:%i:%s:%y:%z' "$disk"|cmp - before
grep -aFq "Linux version $release " return.log
grep -aFq 'EXT4-fs (sda21): mounted filesystem' return.log
grep -aq 'unit=systemd-pstore .*res=success' return.log
if grep -aqE 'Kernel panic|Entering emergency mode|I/O error|EXT4-fs \(sda22\)' return.log;then exit 1;fi
# Keep only the routing events, even if the later journal check fails.
sed -n -E 's/^.*sched_process_exec: filename=\/usr\/libexec\/(uke-[a-z-]+) pid=.*/\1/p' return.log >"$logs/route"
check_route "$logs/route" || {
    echo 'Shared initrd did not complete the Android probe and Fedora fallback sequence' >&2
    exit 1
}
grep -aFq 'Startup finished in ' return.log || {
    echo 'Fedora did not finish startup before the VM stopped' >&2
    exit 1
}
echo 'PASS Android preference, adapter invocation and Fedora fallback on an incomplete Android disk'
read_root |dd of=linux.ext4 bs=4M conv=sparse status=none
e2fsck -p -E journal_only linux.ext4 >replay.log
debugfs -R 'dump /var/lib/systemd/pstore/console-ramoops-0 console' linux.ext4
stat -c 'Archived console bytes %s' console
check --archive console
mid=$(debugfs -R 'ls -l /var/log/journal' linux.ext4 2>/dev/null|awk 'length($NF)==32{print $NF}')
[[ $mid =~ ^[0-9a-f]{32}$ ]]
debugfs -R "dump /var/log/journal/$mid/system.journal system.journal" linux.ext4 2>/dev/null
check --journal system.journal || {
    echo 'Fedora returned but the tagged pstore result could not be verified in the system journal' >&2
    # Report only aggregate counts. A text match without the trusted
    # service fields must never satisfy the boot evidence check.
    if [[ -s system.journal ]];then
        journalctl --file=system.journal --quiet --no-pager --all --output=json \
            --output-fields=_COMM,_SYSTEMD_UNIT --grep='^PStore console-ramoops-0 ' |
            jq -sc '{entries:length,comm:map(select(._COMM=="systemd-pstore"))|length,
                     unit:map(select(._SYSTEMD_UNIT=="systemd-pstore.service"))|length}' >&2 || :
        if guest_archive_matches_field system.journal console;then
            echo 'Journal FILE matches the archive. Service attribution remains unverified.' >&2
        else
            echo 'Could not match one native root journal FILE to the archive.' >&2
        fi
    else
        echo 'No nonempty system journal in the restored root' >&2
    fi
    exit 1
}
echo 'PASS diskless NO_TEE and restart recovered from Fedora pstore archive and journal'
sha256sum core.rpm ram.img shared/kernel state host.dtb console >"$logs/digests"
