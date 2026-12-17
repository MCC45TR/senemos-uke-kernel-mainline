#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. The Uke board sets VENDOR_SECURITY_PATCH to BOOT_SECURITY_PATCH.
# This is the build profile's declaration, independent of the framework SPL.
penguin_boot_patch=2026-01-01

penguin_check_board_patch() {
    awk -v patch="$penguin_boot_patch" '
        /^[[:space:]]*BOOT_SECURITY_PATCH[[:space:]]/ {
            if ($0!="BOOT_SECURITY_PATCH := " patch) exit 1
            boot++
        }
        /^[[:space:]]*VENDOR_SECURITY_PATCH[[:space:]]/ {
            if ($0!="VENDOR_SECURITY_PATCH := $(BOOT_SECURITY_PATCH)") exit 1
            vendor++
        }
        END { if (boot!=1 || vendor!=1) exit 1 }' "$1"
}

# Check exact names, values and multiplicity. Other partitions such as
# system have their own independently versioned patch level.
penguin_check_boot_properties() {
    local info=$1 part key value
    shift
    for part in "$@"; do
        for key in os_version security_patch; do
            value=17
            if [[ $key == security_patch ]]; then value=$penguin_boot_patch; fi
            awk -v name="com.android.build.$part.$key" -v expected="'$value'" '
                $1=="Prop:" && $2==name {
                    if (NF!=4 || $3!="->" || $4!=expected) exit 1
                    count++
                }
                END { if (count!=1) exit 1 }' "$info" || {
                echo "Missing or conflicting PenguinOS $part.$key" >&2
                return 1
            }
        done
    done
}
