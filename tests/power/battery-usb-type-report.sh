#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
source=${1:?Pass the prepared qcom_battmgr.c}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

cat > "$work/report.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
enum { BATTMGR_USB_PROPERTY_GET = 0x32, USB_ONLINE = 0, USB_TYPE = 6, USB_ADAP_TYPE = 7 };
enum { POWER_SUPPLY_USB_TYPE_SDP = 1, POWER_SUPPLY_USB_TYPE_DCP = 2, POWER_SUPPLY_USB_TYPE_PD = 6 };
union power_supply_propval { int intval; };
struct qcom_battmgr {
    bool lock;
    u32 generation;
    struct { u32 usb_type, adapter_type, online; } usb;
};
struct reply { u32 property, value; int result; bool new_epoch; };
static const struct reply *pending;
static unsigned requests, expected;

static void mutex_lock(bool *lock)
{
    assert(!*lock);
    *lock = true;
}

static void mutex_unlock(bool *lock)
{
    assert(*lock);
    *lock = false;
}

static u32 qcom_battmgr_uke_generation(struct qcom_battmgr *battmgr)
{
    assert(battmgr->lock);
    return battmgr->generation;
}

static int qcom_battmgr_request_property(struct qcom_battmgr *battmgr, u32 opcode,
                                         u32 property, u32 argument)
{
    assert(battmgr->lock && opcode == BATTMGR_USB_PROPERTY_GET && argument == 0);
    assert(requests < expected);
    const struct reply *reply = &pending[requests++];
    assert(reply->property == property);
    if (reply->new_epoch)
        battmgr->generation++;
    if (reply->result)
        return reply->result;
    switch (property) {
    case USB_TYPE: battmgr->usb.usb_type = reply->value; break;
    case USB_ADAP_TYPE: battmgr->usb.adapter_type = reply->value; break;
    case USB_ONLINE: battmgr->usb.online = reply->value; break;
    default: assert(false);
    }
    return 0;
}
C
sed -n '/^static int qcom_battmgr_uke_get_usb_type(/,/^}/p' "$source" >> "$work/report.c"
cat >> "$work/report.c" <<'C'

static void run(const struct reply *replies, unsigned total, int result, int type, u32 legacy)
{
    union power_supply_propval val = { .intval = -1 };
    struct qcom_battmgr battmgr = { .generation = 5, .usb = { 0, 6, 1 } };
    pending = replies;
    expected = total;
    requests = 0;
    assert(qcom_battmgr_uke_get_usb_type(&battmgr, &val) == result);
    assert(!battmgr.lock && requests == expected && val.intval == type);
    assert(battmgr.usb.usb_type == legacy);
}

int main(void)
{
    struct reply replies[] = {
        { USB_TYPE, 1, 0, false }, { USB_ADAP_TYPE, 6, 0, false }, { USB_ONLINE, 1, 0, false },
    };
    run(replies, 3, 0, 6, 1);
    replies[2].value = 0;
    run(replies, 3, 0, 1, 1);
    replies[2] = (struct reply){ USB_ONLINE, 0, -ENODATA, false };
    run(replies, 3, -ENODATA, -1, 1);
    replies[2] = (struct reply){ USB_ONLINE, 1, 0, true };
    run(replies, 3, -EAGAIN, -1, 1);
    replies[2].new_epoch = false;
    replies[1] = (struct reply){ USB_ADAP_TYPE, 0, -EREMOTEIO, false };
    run(replies, 2, 0, 1, 1);
    replies[1].new_epoch = true;
    run(replies, 2, -EAGAIN, -1, 1);
    replies[1] = (struct reply){ USB_ADAP_TYPE, 6, -ETIMEDOUT, false };
    run(replies, 2, -ETIMEDOUT, -1, 1);
    replies[1] = (struct reply){ USB_ADAP_TYPE, 2, 0, false };
    run(replies, 2, 0, 1, 1);
    replies[1].value = UINT32_MAX;
    run(replies, 2, 0, 1, 1);
    replies[0] = (struct reply){ USB_TYPE, 6, 0, false };
    run(replies, 1, 0, 6, 6);
    replies[0] = (struct reply){ USB_TYPE, 2, 0, true };
    run(replies, 1, -EAGAIN, -1, 2);
    replies[0] = (struct reply){ USB_TYPE, 0, -EAGAIN, false };
    run(replies, 1, -EAGAIN, -1, 0);
    puts("Actual USB type reader preserves legacy telemetry and requires a fresh online PD source.");
}
C

"${CC:-cc}" -O2 -std=gnu11 -Wall -Wextra -Werror \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/report.c" -o "$work/report"
"$work/report"
grep -Fq 'return qcom_battmgr_uke_get_usb_type(battmgr, val);' "$source"
