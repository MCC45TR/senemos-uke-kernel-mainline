#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Restage only the two verified PC fixtures. Never execute either GPT tool.
set -Eeuo pipefail
umask 077
export LC_ALL=C
guest=
if [[ ${1:-} == --boot ]];then
    [[ $# == 9 ]] || exit 2
    guest=$(realpath -e "$2")
    image=$(realpath -e "$4")
    generator=$(realpath -e "${GEN_INIT_CPIO:?set the host gen_init_cpio path}")
    [[ $3 =~ ^[0-9a-f]{64}$ && $5 =~ ^[0-9a-f]{64}$ && $(sha256sum <"$guest"|cut -c1-64) == "$3" &&
       $(sha256sum <"$image"|cut -c1-64) == "$5" ]]
    shift 5
fi
[[ $# == 4 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] || {
    echo "Usage: $0 [--boot QEMU SHA256 IMAGE SHA256] PREPARED_OUTPUT CONTROL_RPM CAPTURE.cpio.gz WRITE.cpio.gz" >&2
    exit 2
}
repo=$(realpath -e "$(dirname "$0")/../..")
overlay=$(realpath -e "$1")
export UKE_PROVISION_CONTROL_RPM UKE_PROVISION_FUSER
UKE_PROVISION_CONTROL_RPM=$(realpath -e "$2")
UKE_PROVISION_FUSER=$overlay/uke-provision-fuser.aarch64
capture=$(realpath -e "$3")
write=$(realpath -e "$4")
emu=$(realpath -e "${SENEMOS_QEMU:?use a static ARM64 user emulator}")
digest(){ sha256sum <"$1" |cut -c1-64; }
[[ ${SENEMOS_QEMU_SHA256:-} =~ ^[0-9a-f]{64}$ && $(digest "$emu") == "$SENEMOS_QEMU_SHA256" ]]
[[ $(digest "$capture") == bdd95773ac26934065198e873613938c15496a017f7296bc3debbd1873029801 &&
   $(digest "$write") == 077307d1bc4c7b2568c31daf19cacd5431e6361de73c768049e858d8d4a820ee ]]
(cd "$overlay";sha256sum -c --strict --quiet SHA256SUMS)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1)>2*1024*1024*1024 ))
tar -xJpf "$overlay/senemos-uke-boot-recipe.tar.xz" boot-recipe/src/boot/provision \
    boot-recipe/src/boot/make-initramfs-cpio.sh boot-recipe/src/audit
stager=$work/boot-recipe/src/boot/provision
for f in stage-capture.sh uke-provision-{gadget.service,capture.service,write.service};do
    cmp "$stager/$f" "$repo/boot/image/provision/$f"
done
run(){
    local rc=0
    local -a args=()
    if [[ -n $1 ]]; then args+=("$1"); fi
    timeout 10 bwrap --unshare-all --uid 0 --gid 0 --die-with-parent --cap-drop ALL \
        --ro-bind "$tmp/root" / --ro-bind "$tmp/proc" /proc --tmpfs /run --dev /dev --ro-bind "$tmp/sys" /sys \
        --ro-bind "$emu" /qemu \
        --ro-bind "$tmp/invalidtty" /dev/ttyGS0 \
        --clearenv --setenv PATH /usr/bin /qemu "${4:-/usr/libexec/uke-provision-acm}" "${args[@]}" \
        </dev/null >"$tmp/log" 2>&1 || rc=$?
    if [[ $rc != "$2" ]] || ! grep -Fq "$3" "$tmp/log";then cat "$tmp/log" >&2;exit 1;fi
}
for mode in capture write;do
    tmp=$work/$mode
    root=$tmp/root
    mkdir -p "$root" "$tmp/proc/sys/kernel" "$tmp/sys/firmware/devicetree/base"
    gzip -dc "${!mode}" | (cd "$root";cpio -idm --quiet --no-absolute-filenames -f dev/console)
    touch "$root/qemu" "$tmp/invalidtty"
    echo '7.3.9-4-unstable' >"$tmp/proc/sys/kernel/osrelease"
    printf 'xiaomi,uke\0qcom,sm7675\0' >"$tmp/sys/firmware/devicetree/base/compatible"
    units=$root/usr/lib/systemd/system
    legacy=$root/usr/libexec/senemos-uke/uke-usb-network
    original=$(digest "$legacy")
    mv "$root/usr/libexec/uke-gpt-capture" "$tmp/capture"
    inputs=("$root" "$tmp/capture")
    if [[ $mode == write ]];then
        mv "$root/usr/libexec/uke-gpt-write" "$tmp/write"
        inputs+=("$tmp/write")
    fi
    for name in CONTROL_RPM FUSER;do
        if env "UKE_PROVISION_$name=$tmp/invalidtty" bash "$stager/stage-capture.sh" "${inputs[@]}" >log 2>&1;then exit 1;fi
        [[ ! -e $root/usr/libexec/uke-provision-acm && ! -e $root/usr/libexec/uke-gpt-capture ]]
    done
    bash "$stager/stage-capture.sh" "${inputs[@]}" >flags
    grep -Fxq 'senemos.boot=provision-v1 rd.systemd.unit=uke-provision-capture.target' flags
    if [[ $mode == write ]];then
        grep -Fxq 'senemos.boot=provision-write-v1 rd.systemd.unit=uke-provision-write.target' flags
        cmp "$tmp/write" "$root/usr/libexec/uke-gpt-write"
    else
        [[ $(wc -l <flags) == 1 && ! -e $root/usr/libexec/uke-gpt-write ]]
    fi
    cmp "$tmp/capture" "$root/usr/libexec/uke-gpt-capture"
    [[ $(digest "$legacy") == "$original" ]]
    unit=$units/uke-provision-gadget.service
    for key in Requires After;do grep -Eq "^$key=.* sys-kernel-config.mount$" "$unit";done
    grep -Fxq 'AssertPathIsMountPoint=/sys/kernel/config' "$unit"
    grep -Fxq 'ExecStart=/usr/libexec/uke-provision-acm manual-on' "$unit"
    grep -Fxq 'ExecStop=/usr/libexec/uke-provision-acm manual-off' "$unit"
    systemd-analyze --root="$root" verify "uke-provision-$mode.target" "uke-provision-$mode.service" uke-provision-gadget.service
    run --identity 0 '"selected_kernel_release":true' /usr/bin/uke-boot-status
    run unknown 2 'Usage: uke-usb-network'
    run manual-on 69 'Manual CDC requires the full Type-C profile'
    run manual-off 0 'MANUAL_ACM_DISABLED'
    run -V 0 'fuser (PSmisc)' /usr/bin/fuser
    echo "PASS $mode staging, input rejection, service ordering, ARM64 commands and Type-C refusal"
    if [[ -n $guest ]];then
        awk '/^MemAvailable:/{ok=$2>4*1024*1024}END{exit !ok}' /proc/meminfo
        unlink "$root/qemu"
        bash boot-recipe/src/audit/check-target-payload.sh "$root"
        bash boot-recipe/src/audit/check-target-privacy.sh "$root"
        bash boot-recipe/src/boot/make-initramfs-cpio.sh "$root" "$generator" "$tmp/initrd" 0
        printf 'Repacked %s bytes, original %s bytes\n' "$(stat -c%s "$tmp/initrd")" "$(stat -c%s "${!mode}")"
        # No physical devices, storage, USB passthrough or network. End the
        # VM after the service dependency fails. No forced shutdown in guests.
        boot_flags=$(tail -1 flags)
        timeout -k 3 90 "$guest" -machine virt,gic-version=3,virtio-mmio-transports=1 \
            -cpu max -smp 2 -m 2G -accel tcg -nodefaults -no-reboot -nic none \
            -display none -monitor none -serial stdio -kernel "$image" -initrd "$tmp/initrd" \
            -append "console=ttyAMA0 rdinit=/usr/lib/systemd/systemd rd.systemd.show_status=yes rd.systemd.log_target=console rd.systemd.log_level=debug systemd.log_color=0 $boot_flags" \
            >"$tmp/console" 2>&1 &
        pid=$!
        while kill -0 "$pid" 2>/dev/null;do
            if (( $(stat -c%s "$tmp/console")>2097152 )) ||
                grep -aqE "Kernel panic|uke-provision-$mode.service/start failed with result" "$tmp/console";then break;fi
            sleep 1
        done
        kill "$pid" 2>/dev/null || :
        wait "$pid" || :
        (( $(stat -c%s "$tmp/console")<2097152 ))
        awk -v mode="$mode" '
            /Run \/usr\/lib\/systemd\/systemd as init process/ {init++}
            /uke-provision-gadget.service: Main process exited, code=exited, status=69\/UNAVAILABLE/ && init {refused++}
            $0 ~ "uke-provision-" mode "[.]service/start failed with result .dependency." && refused {skipped++}
            /Kernel panic|Ordering cycle|Unknown key|Mounted sysroot.mount|Switching root|Executing: .*uke-gpt-(write|capture)/ {bad=1}
            END{exit (bad || init!=1 || refused!=1 || skipped!=1)}
        ' "$tmp/console" || {
            grep -aE 'uke-provision|Kernel panic|Ordering cycle|Unknown key' "$tmp/console" |tail -16 >&2
            exit 1
        }
        echo "PASS diskless $mode guest refused absent Type-C and skipped the GPT service"
    fi
done
