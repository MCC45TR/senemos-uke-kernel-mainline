#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# -ge 2 ]]
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
kernel=$(realpath -e -- "$1")
out=$(realpath -e -- "$2")
shift 2
config=$out/.config
base=$out/uke-peer-log-before.config
inverse=$out/uke-peer-log-inverse.config

[[ ! -e $base && ! -e $inverse ]]
for requirement in CONFIG_OF=y CONFIG_RPMSG=y CONFIG_EVENT_TRACING=y; do
    grep -Fxq "$requirement" "$config"
done
[[ $(grep -Fxc '# CONFIG_QCOM_PMIC_PDCHARGER_ULOG is not set' "$config") == 1 ]]
cp -- "$config" "$base"
bash "$kernel/scripts/config" --file "$config" --enable QCOM_PMIC_PDCHARGER_ULOG
make -s -C "$kernel" O="$out" "$@" olddefconfig
bash "$assets/project-config.sh" "$config" > "$inverse"
cmp -- "$base" "$inverse"
