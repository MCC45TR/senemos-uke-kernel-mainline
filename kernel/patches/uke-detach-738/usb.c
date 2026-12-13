// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#define PHY_HOST_MODE 1
enum phy_mode { PHY_MODE_USB_HOST, PHY_MODE_USB_DEVICE, UNSUPPORTED };
struct usb_repeater { unsigned int flags; };
struct msm_eusb2_phy {
	struct usb_repeater *ur;
	struct { unsigned int flags; } phy;
	bool generic_lock, generic_initialized;
	int init_error;
};
struct phy { struct msm_eusb2_phy *priv; };
#define phy_get_drvdata(p) ((p)->priv)
#define mutex_lock(p) do { assert(!*(p)); *(p) = true; } while (0)
#define mutex_unlock(p) do { assert(*(p)); *(p) = false; } while (0)
static int result, calls;
static unsigned int applied;
static int usb_repeater_init(struct usb_repeater *r)
{
	calls++;
	applied = r->flags;
	return result;
}
#include "mode.inc"
int main(void)
{
	struct usb_repeater r = { .flags = 8 };
	struct msm_eusb2_phy data = { .ur = &r, .phy.flags = 8, .generic_initialized = true };
	struct phy p = { &data };

	assert(uke_eusb2_generic_mode(&p, UNSUPPORTED, 0) == -EOPNOTSUPP && !calls);
	result = -ETIMEDOUT;
	assert(uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) == result);
	assert(calls == 1 && applied == 9 && r.flags == 8 && data.phy.flags == 8);
	assert(uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) == result && calls == 2);
	result = 0;
	assert(!uke_eusb2_generic_mode(&p, PHY_MODE_USB_DEVICE, 0) && calls == 3);
	assert(applied == 8 && !data.init_error);
	assert(!uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) && calls == 4);
	assert(r.flags == 9 && data.phy.flags == 9);
	assert(!uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) && calls == 4);
	result = -EIO;
	assert(uke_eusb2_generic_mode(&p, PHY_MODE_USB_DEVICE, 0) == result);
	assert(data.phy.flags == 9 && r.flags == 9 && calls == 5);
	result = 0;
	assert(!uke_eusb2_generic_mode(&p, PHY_MODE_USB_DEVICE, 0) && calls == 6);
	assert(!data.init_error && r.flags == 8 && data.phy.flags == 8);
	data.generic_initialized = false;
	data.init_error = -ESHUTDOWN;
	assert(uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) == -ESHUTDOWN && calls == 6);
	data.init_error = 0;
	assert(!uke_eusb2_generic_mode(&p, PHY_MODE_USB_HOST, 0) && calls == 6);
	assert(!data.generic_lock && r.flags == 9 && data.phy.flags == 9);
	puts("eUSB2 role publication, repeated failure and power error checks passed");
}
