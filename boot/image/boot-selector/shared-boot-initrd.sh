#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu

. /usr/libexec/uke-shared-boot-routing

profile=/etc/uke-shared-boot.profile
selector=/usr/libexec/uke-boot-selector
android=/usr/libexec/uke-android-first-stage
rescue=/usr/libexec/uke-shared-rescue

trusted_file() {
    [ -f "$1" ] && [ ! -L "$1" ] && [ "$(stat -c '%u:%g:%a' -- "$1")" = "$2" ]
}

partuuid() {
    [ "${#1}" = 36 ] && printf '%s\n' "$1" | grep -Eq '^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$'
}

# Keep noglob local to untrusted command-line tokens. resolve_partition
# needs pathname expansion for its duplicate partition label check.
root_is_fedora() (
    selected=''
    set -f
    for arg in $(cat /proc/cmdline); do
        case "$arg" in
            root=PARTLABEL=linux) [ -z "$selected" ] || return 1; selected=linux;;
            root=*) return 1;;
        esac
    done
    [ "$selected" = linux ]
)

shared_boot_normal() {
    "$selector" normal-boot
}

shared_boot_load_profile() {
    trusted_file "$profile" 0:0:644 && [ "$(stat -c '%s' -- "$profile")" -le 512 ] &&
        root_is_fedora || return 1
    {
        IFS= read -r schema && IFS= read -r release || return 1
        extra=''
        if IFS= read -r extra || [ -n "$extra" ]; then return 1; fi
    } < "$profile"
    [ "$schema" = uke-shared-boot-v1 ] && [ "$release" = "$(uname -r)" ]
}

shared_boot_read_registration() {
    state_node=$(readlink -f /dev/disk/by-partlabel/uke_boot_state) || return 1
    [ -b "$state_node" ] || return 1
    property=$(udevadm info --query=property --name="$state_node" | grep '^ID_PART_ENTRY_UUID=') || return 1
    state_id=${property#ID_PART_ENTRY_UUID=}
    partuuid "$state_id" && [ "$(resolve_partition "$state_id" uke_boot_state)" = "$state_node" ] || return 1
    layout=$("$selector" registration "$state_id") || return 1
    IFS=' ' read -r fedora_id android_id super_id rescue_id extra <<EOF
$layout
EOF
    [ -z "$extra" ] || return 1
    for id in "$fedora_id" "$android_id" "$super_id"; do partuuid "$id" || return 1; done
    [ "$rescue_id" = '-' ] || partuuid "$rescue_id"
}

shared_boot_settle() {
    udevadm settle --timeout=25
}

resolve_partition() {
    id=$1 label=$2
    node=$(readlink -f "/dev/disk/by-partuuid/$id") || return 1
    [ -b "$node" ] && [ "$node" = "$(readlink -f "/dev/disk/by-partlabel/$label")" ] || return 1
    number=$(stat -c '%Hr:%Lr' "$node") || return 1
    sysfs=$(readlink -f "/sys/dev/block/$number") || return 1
    case "$sysfs" in /sys/devices/*/1d84000.ufshc/*/block/*) ;; *) return 1;; esac
    [ -r "$sysfs/partition" ] && grep -Fxq "PARTNAME=$label" "$sysfs/uevent" &&
        grep -Fxq "PARTUUID=$id" "$sysfs/uevent" || return 1
    count=0
    for metadata in /sys/class/block/*/uevent; do
        if [ -r "$metadata" ] && grep -Fxq "PARTNAME=$label" "$metadata"; then count=$((count + 1)); fi
    done
    [ "$count" = 1 ] || return 1
    printf '%s\n' "$node"
}

shared_boot_probe_fedora() {
    fedora_device=$(resolve_partition "$fedora_id" linux) || return 1
    [ "$(blkid -p -s TYPE -o value "$fedora_device")" = ext4 ]
}

shared_boot_probe_android() {
    trusted_file "$android" 0:0:755 || return 1
    # The adapter will protect this partition even if the Fedora probe
    # failed. Never accept a replacement partition by its name alone.
    protected_root=$(resolve_partition "$fedora_id" linux) || return 1
    data_device=$(resolve_partition "$android_id" userdata) || return 1
    super_device=$(resolve_partition "$super_id" super) || return 1
    "$android" probe "$data_device" "$super_device" "$release"
}

shared_boot_probe_rescue() {
    [ "$rescue_id" != '-' ] && trusted_file "$rescue" 0:0:755 || return 1
    rescue_device=$(resolve_partition "$rescue_id" fedora_rescue) || return 1
    "$rescue" probe "$rescue_device" "$release"
}

shared_boot_confirm_layout() {
    probe_marker=/run/uke-shared-boot-probed
    if mkdir "$probe_marker" 2>/dev/null; then
        if ! "$selector" probe-confirmed "$state_id" >/dev/null; then
            rmdir "$probe_marker"
            return 1
        fi
    else
        [ -d "$probe_marker" ] && [ ! -L "$probe_marker" ] || return 1
    fi
}

shared_boot_select() {
    "$selector" route-registered "$state_id" "$@"
}

shared_boot_publish() {
    "$selector" publish "$state_id" >/dev/null
}

shared_boot_prepare_android() {
    # Revalidate after the menu wait and before changing any block flags.
    [ "$protected_root" = "$(resolve_partition "$fedora_id" linux)" ] &&
        [ "$data_device" = "$(resolve_partition "$android_id" userdata)" ] &&
        [ "$super_device" = "$(resolve_partition "$super_id" super)" ] || return 1
    "$android" prepare "$data_device" "$super_device" "$release" /sysroot.android &&
        grep -Eq ' /sysroot\.android [^ ]+ (.* )?- tmpfs ' /proc/self/mountinfo &&
        { trusted_file /sysroot.android/init 0:0:750 || trusted_file /sysroot.android/init 0:0:755; }
}

shared_boot_prepare_rescue() {
    "$rescue" prepare "$rescue_device" "$release" /sysroot.rescue &&
        grep -Eq ' /sysroot\.rescue [^ ]+ (.* )?- ' /proc/self/mountinfo
}

shared_boot_switch() {
    /usr/bin/systemctl --no-block switch-root "$@" || return 1
    # systemd terminates this service as part of the accepted switch-root.
    # Keep the ordinary Fedora mount blocked if the transition stalls.
    sleep 45
    return 1
}

shared_boot_switch_android() {
    shared_boot_switch /sysroot.android /init
}

shared_boot_switch_rescue() {
    shared_boot_switch /sysroot.rescue
}

shared_boot_menu_display() {
    # Only the registered interactive selector requests this path. Keep the
    # emergency driver's automatic loading restrictions intact for udev.
    [ -r /etc/initrd-release ] && shared_boot_normal && shared_boot_load_profile || return 1
    line=$(cat /proc/cmdline) || return 1
    case "$line" in *senemos.debug=cdc-acm*) return 1;; esac
    # Match the signed emergency display stack. Panel and touch depend on
    # the preceding module already being active. Never invoke a login shell.
    timeout -k 1s 8s modprobe --ignore-install msm &&
        timeout -k 1s 4s modprobe --ignore-install panel_xiaomi_o82 &&
        timeout -k 1s 4s modprobe --ignore-install nt36532_uke_touch &&
        udevadm settle --timeout=2
}

case $#:${1-} in
    0:) shared_boot_coordinate;;
    1:--prepare-menu) shared_boot_menu_display;;
    *) exit 2;;
esac
