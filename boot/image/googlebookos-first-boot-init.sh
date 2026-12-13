#!/gbos/busybox sh
# SPDX-License-Identifier: MIT
# Run as the opt-in ramdisk entrypoint, then exec the original Android init.
bb=/gbos/busybox
[ "$$" = 1 ] || exit 64
umask 077
unset ENV
export PATH=/gbos

report() {
    printf '<5>UKE_GBOS_FIRST_BOOT %s\n' "$*" > /dev/kmsg 2>/dev/null ||
        printf 'UKE_GBOS_FIRST_BOOT %s\n' "$*" > /dev/console 2>/dev/null || :
}

start_usb_capture() {
    "$bb" mount -t proc -o nosuid,nodev,noexec proc /proc || return 1
    "$bb" mount -t sysfs -o nosuid,nodev,noexec sysfs /sys || return 1
    "$bb" mount -t devtmpfs -o nosuid,noexec devtmpfs /dev || return 1
    [ -c /dev/kmsg ] || "$bb" mknod -m 600 /dev/kmsg c 1 11 || return 1
    report "stage=diagnostic-init release=$("$bb" uname -r)"
    . /gbos/usb-role
    gbos_usb_select_role || return 1
    report "stage=role-selected mode=$expected_mode"

    while IFS= read -r module; do
        [ -n "$module" ] || continue
        case $module in
            qcom_q6v5_pas.ko)
                if ! failure=$("$bb" timeout -s KILL 16 "$bb" sh /gbos/stage-adsp); then
                    report "stage=adsp firmware=refused reason=${failure:-staging-error}"
                    continue
                fi
                report 'stage=adsp firmware=verified'
                ;;
        esac
        "$bb" insmod "/gbos/modules/$module" || {
            name=${module%.ko}
            name=$(printf '%s' "$name" | "$bb" tr '-' '_')
            [ -d "/sys/module/$name" ] || report "stage=module name=$module status=failed"
        }
    done < /gbos/modules/modules.load

    attempt=0
    until gbos_usb_role_ready; do
        attempt=$((attempt + 1))
        [ "$attempt" -lt 20 ] || { report 'stage=usb role=unavailable'; return 1; }
        "$bb" sleep 1
    done

    "$bb" mount -t configfs -o nosuid,nodev,noexec configfs /sys/kernel/config || return 1
    gadget=/sys/kernel/config/usb_gadget/gbos_first_boot
    "$bb" mkdir "$gadget" || return 1
    printf '0x1d6b\n' > "$gadget/idVendor" && printf '0x0104\n' > "$gadget/idProduct" || return 1
    "$bb" mkdir "$gadget/strings/0x409" "$gadget/configs/c.1" "$gadget/functions/acm.gs0" || return 1
    printf 'Senemos\n' > "$gadget/strings/0x409/manufacturer" &&
        printf 'Uke GBOS first boot log\n' > "$gadget/strings/0x409/product" || return 1
    "$bb" ln -s "$gadget/functions/acm.gs0" "$gadget/configs/c.1/acm.gs0" || return 1
    tty_device=$("$bb" cat /sys/class/tty/ttyGS0/dev) || return 1
    case $tty_device in
        *[!0-9:]*|:*|*:|*:*:*) return 1 ;;
        *:*) ;;
        *) return 1 ;;
    esac
    "$bb" mknod -m 600 /gbos/ttyGS0 c "${tty_device%:*}" "${tty_device#*:}" || return 1
    gbos_usb_role_ready && printf '%s\n' "$udc" > "$gadget/UDC" || return 1
    report 'stage=usb transport=cdc-acm'
    # Open the kernel log and gadget control before Android replaces the ramdisk.
    # The timeout also bounds waits for a host that never opens the ACM port.
    "$bb" sh -s 3</dev/kmsg 4>"$gadget/UDC" </gbos/usb-capture &
    return 0
}

if start_usb_capture; then
    report 'stage=handoff android-init=/init'
else
    [ -z "${gadget:-}" ] || printf '\n' > "$gadget/UDC" 2>/dev/null || :
    report 'stage=handoff android-init=/init usb=unavailable'
fi
# First-stage init mounts these paths with its own permissions and labels.
"$bb" umount /dev 2>/dev/null || :
"$bb" umount /proc 2>/dev/null || :
# Configfs's child mount stays available to the capture process after a lazy
# detach. Android mounts its own sysfs and can use the UDC after capture exits.
"$bb" umount -l /sys 2>/dev/null || :
exec /init "$@"
