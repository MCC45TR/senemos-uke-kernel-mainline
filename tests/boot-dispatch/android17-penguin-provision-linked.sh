#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only test of the forced initrd from a verified provisioning boot image.
# Only bootconfig is supplied externally. No disk, NIC or USB device.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 7 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' &&
   $1 =~ ^(capture|write)$ && $3 =~ ^[a-f0-9]{64}$ && $5 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 capture|write BOOT_IMG BOOT_SHA QEMU QEMU_SHA BOOT_CODEC EXTRACT_IKCONFIG" >&2
    exit 2
}
profile=$1
input=$(realpath -e "$2")
q=$(realpath -e "$4")
codec=$(realpath -e "$6")
ik=$(realpath -e "$7")
[[ -f $input && $(stat -c%s "$input") == 100663296 && -x $q && -x $codec && -x $ik ]]
tmp=$(mktemp -d)
pid=
cleanup(){
    if [[ -n $pid ]];then kill "$pid" 2>/dev/null || :;wait "$pid" || :;fi
    find "$tmp" -depth -delete
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
cd "$tmp"
(( $(df -B1 --output=avail .|tail -1)>1024*1024*1024 ))
awk '/^MemAvailable:/{ok=$2>4*1024*1024}END{exit !ok}' /proc/meminfo
cp --reflink=auto "$input" boot.img
[[ $(sha256sum <boot.img|cut -c1-64) == "$3" && $(sha256sum <"$q"|cut -c1-64) == "$5" ]]
"$codec" extract boot.img Image
"$ik" Image >config
grep -Fxq CONFIG_INITRAMFS_FORCE=y config
grep -Fxq CONFIG_CMDLINE_FORCE=y config
boot=provision-v1
if [[ $profile == write ]];then boot=provision-write-v1;fi
cmdline=$(sed -n 's/^CONFIG_CMDLINE="\([^"]*\)"$/\1/p' config)
flags="senemos.boot=$boot rd.systemd.unit=uke-provision-$profile.target"
[[ $cmdline == 'rdinit=/usr/lib/systemd/systemd '*" $flags" ]]
prefix=${cmdline%" $flags"}
[[ $prefix != *senemos.boot=* && $prefix != *systemd.unit=* && $prefix != *senemos.debug=* ]]
cat >args <<'CFG'
kernel.printk.devkmsg = "on"
kernel.printk.ignore_loglevel = "1"
kernel.rd.systemd.log_target = "console"
kernel.rd.systemd.log_level = "debug"
kernel.rd.systemd.show_status = "yes"
kernel.tp_printk = 1
kernel.trace_event = "sched:sched_process_exec"
kernel.systemd.journald.forward_to_console = "yes"
kernel.systemd.journald.max_level_console = "info"
kernel.systemd.log_target = "console"
kernel.systemd.log_level = "debug"
CFG
touch cfg;bootconfig -a args cfg >/dev/null
timeout -k 4 85 "$q" -machine virt,gic-version=3,virtio-mmio-transports=1 -cpu max -smp 2 -m 2G -accel tcg \
 -nodefaults -no-reboot -display none -nic none -monitor none -serial stdio \
 -kernel Image -initrd cfg -append bootconfig >console 2>&1 &
pid=$!
while kill -0 "$pid" 2>/dev/null;do
    (( $(stat -c%s console)<4194304 ))
    if grep -aqE "Kernel panic|uke-provision-$profile.service/start failed with result" console;then break;fi
    sleep 1
done
kill "$pid" 2>/dev/null || :
wait "$pid" || :
pid=
(( $(stat -c%s console)<4194304 ))
awk -v mode="$profile" '
    /Run \/usr\/lib\/systemd\/systemd as init process/ {init++}
    /sched_process_exec: filename=\/usr\/libexec\/uke-provision-acm / && init {execs++}
    /uke-provision-gadget.service: Main process exited, code=exited, status=69\/UNAVAILABLE/ && execs {refused++}
    $0 ~ "uke-provision-" mode "[.]service/start failed with result .dependency." && refused {skipped++}
    /Kernel panic|Ordering cycle|Mounted sysroot.mount|Switching root|sched_process_exec: filename=.*uke-gpt-(capture|write)/ {bad=1}
    END{exit (bad || init!=1 || execs!=1 || refused!=1 || skipped!=1)}
' console || {
    grep -aE 'uke-provision-gadget.service: Main process exited|Kernel panic|Ordering cycle' console |tail -4 >&2
    echo "Missing verified ACM refusal and GPT dependency failure for $profile" >&2
    exit 1
}
sha256sum Image config cfg console
echo "PASS linked $profile refused unavailable Type-C and skipped GPT"
