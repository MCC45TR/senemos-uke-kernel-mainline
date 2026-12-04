#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]]
for item in 'CONFIG_CORESIGHT_SOURCE_ETM4X=m' 'CONFIG_PID_IN_CONTEXTIDR=y' \
    '# CONFIG_ETM4X_IMPDEF_FEATURE is not set' '# CONFIG_CORESIGHT_TRBE is not set'; do
    [[ $(grep -Fxc "$item" "$1") == 1 ]]
done
sed -e 's/^CONFIG_CORESIGHT_SOURCE_ETM4X=m$/# CONFIG_CORESIGHT_SOURCE_ETM4X is not set/' \
    -e 's/^CONFIG_PID_IN_CONTEXTIDR=y$/# CONFIG_PID_IN_CONTEXTIDR is not set/' \
    -e '/^# CONFIG_ETM4X_IMPDEF_FEATURE is not set$/d' \
    -e '/^# CONFIG_CORESIGHT_TRBE is not set$/d' "$1"
