# SPDX-License-Identifier: MIT
# Sourced by the initramfs boot service.

shared_boot_coordinate() {
    shared_boot_normal || return 0
    shared_boot_load_profile || return 1
    shared_boot_settle || return 1
    # Without installer registration the normal Fedora root guard owns boot.
    shared_boot_read_registration || return 0
    fedora_ready=0 android_ready=0 rescue_ready=0
    if shared_boot_probe_fedora; then fedora_ready=1; fi
    if shared_boot_probe_android; then android_ready=1; fi
    if shared_boot_probe_rescue; then rescue_ready=1; fi

    if [ "$fedora_ready:$android_ready" = 1:1 ]; then
        # Count the observation only after both boot paths and storage match.
        # A failed state write leaves the existing Fedora path usable.
        if ! shared_boot_confirm_layout; then android_ready=0; fi
    fi
    route=$(shared_boot_select "$fedora_ready" "$android_ready" "$rescue_ready") || return 1
    case "$route" in
        android)
            [ "$android_ready" = 1 ] || return 1
            if shared_boot_prepare_android; then
                shared_boot_switch_android
                return 1
            fi
            # Once preparation has started, the adapter may own devices.
            # Leave recovery in control instead of mounting Fedora over them.
            return 1;;
        rescue)
            [ "$rescue_ready" = 1 ] || return 1
            shared_boot_prepare_rescue && shared_boot_switch_rescue
            return 1;;
        fedora)
            [ "$fedora_ready" = 1 ] || return 1
            if [ "$android_ready" = 1 ]; then shared_boot_publish || :; fi
            return 0;;
        *) return 1;;
    esac
}
