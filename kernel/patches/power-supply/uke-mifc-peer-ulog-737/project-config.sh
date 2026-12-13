#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 1 ]]
[[ $(grep -Ec '^(CONFIG_QCOM_PMIC_PDCHARGER_ULOG=|# CONFIG_QCOM_PMIC_PDCHARGER_ULOG is not set$)' "$1") == 1 ]]
grep -Fxq 'CONFIG_QCOM_PMIC_PDCHARGER_ULOG=y' "$1"
sed 's/^CONFIG_QCOM_PMIC_PDCHARGER_ULOG=y$/# CONFIG_QCOM_PMIC_PDCHARGER_ULOG is not set/' "$1"
