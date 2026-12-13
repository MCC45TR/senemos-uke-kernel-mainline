# SPDX-License-Identifier: GPL-2.0-only
# Compatibility entry point for diagnostics that source this file from Bash.
read_power_profile() (
    set -eu
    repo=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
    make -s -C "$repo" build/host/graphics-probe
    exec "$repo/build/host/graphics-probe" power-profile
)
