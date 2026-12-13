#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
source_file=$(realpath -e -- "$1")
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define IS_ENABLED(x) x
C
awk '
    /^enum uke_xm_status_property \{/ { emit = 1 }
    /^static bool qcom_battmgr_uke_oem_status_property\(/ { emit = 1 }
    emit { print; if (/^}/) emit = 0 }
' "$source_file"
cat <<'C'
int main(void)
{
	assert(UKE_XM_FG1_QMAX == 181);
	assert(UKE_XM_FG1_RM == 182);
	assert(UKE_XM_FG1_FCC == 183);
	assert(UKE_XM_FG1_RSOC == 194);
	assert(qcom_battmgr_uke_oem_status_property(181) ==
	       !!CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS);
	assert(qcom_battmgr_uke_oem_status_property(182) ==
	       !!CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS);
	assert(qcom_battmgr_uke_oem_status_property(183) ==
	       !!CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS);
	assert(!qcom_battmgr_uke_oem_status_property(180));
	assert(!qcom_battmgr_uke_oem_status_property(184));
	assert(!qcom_battmgr_uke_oem_status_property(195));
}
C
} > "$temp/check.c"
for mode in 0 1; do
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
        -DCONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=$mode "$temp/check.c" -o "$temp/check"
    "$temp/check"
done
for field in QMAX RM FCC; do
    lower=${field,,}
    grep -A1 -Fx "UKE_OEM_STATUS_ATTR(uke_oem_fg1_${lower}_raw, UKE_INPUT_SUSPEND_GET," "$source_file" |
        grep -F "UKE_XM_FG1_${field}, true);" >/dev/null
    grep -F "&dev_attr_uke_oem_fg1_${lower}_raw.attr.attr," "$source_file" >/dev/null
done
printf '%s\n' 'FG1 fixed GET allowlist, signed values and disabled configuration passed.'
