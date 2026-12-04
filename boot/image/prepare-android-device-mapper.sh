#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Resolve the Android device-mapper settings before building the common modules.
set -Eeuo pipefail
export LC_ALL=C
if [[ $# == 2 && $1 == --project ]]; then
    exec awk '
        $0 == "CONFIG_DM_VERITY_FEC=y" { fec++; $0 = "# CONFIG_DM_VERITY_FEC is not set" }
        $0 == "CONFIG_DM_SNAPSHOT=m" { snapshot++; $0 = "# CONFIG_DM_SNAPSHOT is not set" }
        $0 == "CONFIG_DM_DEFAULT_KEY=m" { default_key++; $0 = "# CONFIG_DM_DEFAULT_KEY is not set" }
        { print }
        END { if (fec != 1 || snapshot != 1 || default_key != 1) exit 1 }
    ' "$2"
fi
[[ $# -ge 2 ]]
tree=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
shift 2
config=$build/.config
options=(DM_VERITY_FEC=y DM_SNAPSHOT=m DM_DEFAULT_KEY=m)
config_patterns=()
ready=true

for option in CONFIG_BLK_DEV_DM=m CONFIG_DM_BUFIO=m CONFIG_DM_VERITY=m \
              CONFIG_REED_SOLOMON=y CONFIG_REED_SOLOMON_DEC8=y \
              CONFIG_BLK_INLINE_ENCRYPTION=y CONFIG_FS_ENCRYPTION_INLINE_CRYPT=y; do
    grep -Fxq -- "$option" "$config"
done
for option in "${options[@]}"; do
    pattern="^(CONFIG_$option|# CONFIG_${option%=*} is not set)$"
    [[ $(grep -Ec "$pattern" "$config") == 1 ]]
    config_patterns+=(-e "$pattern")
    if ! grep -Fxq "CONFIG_$option" "$config"; then ready=false; fi
done
if [[ $ready == true ]]; then exit 0; fi

work=$(mktemp -d "$build/.android-device-mapper.XXXXXXXX")
cp -p -- "$config" "$work/before"
restore_on_failure() {
    local status=$?
    trap - EXIT
    if ((status)) && ! cp -p -- "$work/before" "$config"; then
        printf 'The original Kconfig is retained at %s\n' "$work/before" >&2
        exit 44
    fi
    find "$work" -depth -delete
    exit "$status"
}
trap restore_on_failure EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

bash "$tree/scripts/config" --file "$config" --enable DM_VERITY_FEC --module DM_SNAPSHOT --module DM_DEFAULT_KEY
make -C "$tree" O="$build" "$@" olddefconfig
for option in "${options[@]}"; do
    grep -Fxq "CONFIG_$option" "$config"
done
grep -Ev "${config_patterns[@]}" "$work/before" > "$work/expected"
grep -Ev "${config_patterns[@]}" "$config" > "$work/resolved"
cmp -- "$work/expected" "$work/resolved"
