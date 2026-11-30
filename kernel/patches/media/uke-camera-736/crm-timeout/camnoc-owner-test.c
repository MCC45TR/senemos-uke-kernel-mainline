// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#define CAM_CC_CRM_BW 1
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
typedef uint32_t u32;
static unsigned char crm[0x2000], crmc[0x2000];
static struct {
    void *dev;
    int primary_error;
    int fault;
} cam_cc_power;
static struct cam_cc_crm_transport {
    unsigned char *base;
    unsigned int pending_kind, pending_resource;
    bool pending;
} unused __attribute__((unused));
static struct {
    unsigned char *base;
    bool owned, checked, firmware_enabled;
} cam_cc_crm_guard;
static struct {
    unsigned char *base;
    void *dev;
    bool owned;
} cam_cc_crmc_resource;
static int blocked, checks, reads, logs;

static int cam_cc_power_access(void *ctx, unsigned int reg)
{
    assert(ctx == &cam_cc_power && reg == 0 && !cam_cc_power.fault);
    checks++;
    return blocked;
}
static u32 readl(const unsigned char *addr)
{
    assert(!cam_cc_power.fault);
    reads++;
    if (addr == crm + 0xc)
        return 1;
    if (addr == crmc + 0x100c)
        return 2;
    assert(addr == crmc + 0x11a0);
    return 3;
}
static void dev_err(void *dev, const char *format, u32 enabled, u32 level, u32 seq)
{
    assert(dev == cam_cc_power.dev && format && enabled == 1 && level == 2 && seq == 3);
    assert(!cam_cc_power.fault && reads == 3);
    logs++;
}
#include "owner.inc"

static void prepare(void)
{
    cam_cc_power.dev = &cam_cc_power;
    cam_cc_power.primary_error = 0;
    cam_cc_power.fault = 0;
    cam_cc_crm_owner_transport.base = crm;
    cam_cc_crm_owner_transport.pending_kind = CAM_CC_CRM_BW;
    cam_cc_crm_owner_transport.pending_resource = 0;
    cam_cc_crm_owner_transport.pending = true;
    cam_cc_crm_guard.base = crm;
    cam_cc_crm_guard.owned = true;
    cam_cc_crm_guard.checked = true;
    cam_cc_crm_guard.firmware_enabled = true;
    cam_cc_crmc_resource.base = crmc;
    cam_cc_crmc_resource.dev = &cam_cc_power;
    cam_cc_crmc_resource.owned = true;
    blocked = checks = reads = logs = 0;
}
static void failure(int reason, int expected_checks, bool snapshot)
{
    cam_cc_crm_owner_fault(&cam_cc_power, reason);
    assert(cam_cc_power.fault == -EIO && cam_cc_power.primary_error == reason);
    assert(reads == (snapshot ? 3 : 0) && logs == snapshot && checks == expected_checks);
}
int main(void)
{
    prepare();
    failure(-ETIMEDOUT, 1, true);
    cam_cc_crm_owner_fault(&cam_cc_power, -EINVAL);
    assert(reads == 3 && logs == 1 && cam_cc_power.primary_error == -ETIMEDOUT);
    prepare(); failure(-EIO, 0, false);
    prepare(); cam_cc_crm_owner_transport.pending = false; failure(-ETIMEDOUT, 0, false);
    prepare(); cam_cc_crm_owner_transport.pending_kind = 0; failure(-ETIMEDOUT, 0, false);
    prepare(); cam_cc_crm_owner_transport.pending_resource = 1; failure(-ETIMEDOUT, 0, false);
    prepare(); cam_cc_crm_guard.checked = false; failure(-ETIMEDOUT, 0, false);
    prepare(); cam_cc_crm_guard.base = crmc; failure(-ETIMEDOUT, 0, false);
    prepare(); cam_cc_crmc_resource.dev = &cam_cc_crm_guard; failure(-ETIMEDOUT, 0, false);
    prepare(); blocked = -EIO; failure(-ETIMEDOUT, 1, false);
    prepare(); cam_cc_crm_owner_fault(NULL, -ETIMEDOUT);
    assert(!cam_cc_power.fault && !reads && !logs);
    puts("One-shot CAMNOC snapshot and fault policy passed ten cases");
}
