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
before=$out/uke-coresight-cpu.before.config
projected=$out/uke-coresight-cpu.projected.config
for option in CONFIG_CORESIGHT=m CONFIG_CORESIGHT_LINKS_AND_SINKS=m \
    CONFIG_CORESIGHT_LINK_AND_SINK_TMC=m '# CONFIG_CORESIGHT_SOURCE_ETM4X is not set' \
    '# CONFIG_PID_IN_CONTEXTIDR is not set'; do
    [[ $(grep -Fxc "$option" "$config") == 1 ]]
done
[[ ! -e $before && ! -e $projected ]]
cp -- "$config" "$before"
bash "$kernel/scripts/config" --file "$config" --module CORESIGHT_SOURCE_ETM4X
make -s -C "$kernel" O="$out" "$@" olddefconfig
bash "$assets/project-config.sh" "$config" > "$projected"
cmp -- "$before" "$projected"
