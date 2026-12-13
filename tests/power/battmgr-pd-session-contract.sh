#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

baseline=$(realpath -e -- "$1")
candidate=$(realpath -e -- "$2")
work=$(mktemp -d)
trap 'for file in "$work"/*; do [[ ! -f $file ]] || unlink "$file"; done; rmdir "$work"' EXIT

function fixture() {
    cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define IS_ENABLED(x) (x)
#define le32_to_cpu(x) (x)
#define PMIC_GLINK_OWNER_BATTMGR 32778
#define PMIC_GLINK_REQ_RESP 1
struct pmic_glink_hdr { u32 owner, type, opcode; };
struct qcom_battmgr_property_request {
	struct pmic_glink_hdr hdr;
	u32 battery, property, value;
};
struct qcom_battmgr {
	struct { bool safety_request; } control;
};

static bool qcom_battmgr_uke_control_live(const struct qcom_battmgr *battmgr,
					bool safety)
{
	return battmgr->control.safety_request && safety;
}
C
    awk '
        /^#define UKE_INPUT_SUSPEND_(GET|SET|PROPERTY)[[:space:]]/ { print }
        /^enum uke_xm_status_property \{/ { emit = 1 }
        /^static bool qcom_battmgr_uke_oem_status_property\(/ { emit = 1 }
        emit { print; if (/^}/) emit = 0 }
    ' "$1"
    cat <<'C'
static int admit(const struct qcom_battmgr *battmgr,
		 const struct qcom_battmgr_property_request *request, size_t len)
{
	const struct pmic_glink_hdr *hdr = &request->hdr;
	u32 opcode = hdr->opcode;
	bool oem_status;
	int ret = 0;
C
    awk '
        /^\tif \(opcode == UKE_INPUT_SUSPEND_GET \|\| opcode == UKE_INPUT_SUSPEND_SET\) \{/ { emit = 1 }
        emit { print; if (/^\t}/) exit }
    ' "$1"
    cat <<'C'
out_unlock:
	return ret;
}

int main(void)
{
	struct qcom_battmgr battmgr = { .control.safety_request = false };
	struct qcom_battmgr_property_request req = {
		.hdr = { PMIC_GLINK_OWNER_BATTMGR, PMIC_GLINK_REQ_RESP, UKE_INPUT_SUSPEND_GET },
	};
	for (u32 property = 0; property < 256; ++property) {
		req.property = property;
		req.hdr.opcode = UKE_INPUT_SUSPEND_GET;
		int read = admit(&battmgr, &req, sizeof(req));
		if (!read) {
			printf("%u\n", property);
			assert(admit(&battmgr, &req, sizeof(req) - 1) == -EACCES);
			req.hdr.owner++;
			assert(admit(&battmgr, &req, sizeof(req)) == -EACCES);
			req.hdr.owner--;
			req.hdr.type++;
			assert(admit(&battmgr, &req, sizeof(req)) == -EACCES);
			req.hdr.type--;
			req.battery = 1;
			assert(admit(&battmgr, &req, sizeof(req)) == -EACCES);
			req.battery = 0;
			req.value = 1;
			assert(admit(&battmgr, &req, sizeof(req)) == -EACCES);
			req.value = 0;
		} else {
			assert(read == -EACCES);
		}
		req.hdr.opcode = UKE_INPUT_SUSPEND_SET;
		assert(admit(&battmgr, &req, sizeof(req)) == -EACCES);
	}
	return 0;
}
C
}

for mode in 0 1; do
    for variant in baseline candidate; do
        fixture "${!variant}" > "$work/fixture.c"
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
            -DCONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=$mode \
            "$work/fixture.c" -o "$work/fixture"
        "$work/fixture" > "$work/$variant-$mode"
    done
done

test ! -s "$work/baseline-0"
cmp "$work/baseline-0" "$work/candidate-0"
{ cat "$work/baseline-1"; printf '%s\n' 19 28 32; } | sort -nu > "$work/expected"
cmp "$work/expected" "$work/candidate-1"

for field in verify_process current_state pdo2; do
    name=uke_oem_pd_${field}_raw
    grep -A1 -Fx "UKE_OEM_STATUS_ATTR($name, UKE_INPUT_SUSPEND_GET," "$candidate" |
        grep -Fx $'\t\t    '"UKE_XM_PD_${field^^}, false);" >/dev/null
    grep -Fx $'\t'"&dev_attr_$name.attr.attr," "$candidate" >/dev/null
done
grep -F '__ATTR(_name, 0400, qcom_battmgr_uke_oem_status_show, NULL)' "$candidate" >/dev/null

printf '%s\n' 'Only the three fitted scalar reads were added. XM writes and malformed requests remain refused.'
