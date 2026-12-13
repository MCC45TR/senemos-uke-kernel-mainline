// SPDX-License-Identifier: GPL-2.0-only
/* Validate the SuperSpeed response fields and endpoint-zero policy in memory. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
enum usb_device_state { USB_STATE_ADDRESS, USB_STATE_CONFIGURED };
enum { USB_DR_MODE_OTG = 3, USB_SPEED_SUPER = 5, USB_DEFAULT_BESL_UNSPECIFIED = 0xff };
struct device { bool of_node; };
struct dwc3 {
	struct device *dev;
	int dr_mode, maximum_speed, speed, hird_threshold;
	bool dis_u1_entry_quirk, dis_u2_entry_quirk;
	bool dis_enblslpm_quirk, is_utmi_l1_suspend;
	u32 value, writes;
};
struct usb_gadget { struct dwc3 *dwc; };
struct usb_dcd_config_params {
	u8 besl_baseline, besl_deep, bU1devExitLat;
	uint16_t bU2DevExitLat;
};
static bool uke;
#define BIT(n) (1U << (n))
#define of_machine_is_compatible(s) (uke && !strcmp(s, "xiaomi,uke"))
#define of_device_is_compatible(node, s) ((node) && !strcmp(s, "qcom,sm7675-dwc3-typec"))
#define clamp_t(type, x, low, high) ((type)((x) < (low) ? (low) : (x) > (high) ? (high) : (x)))
#define gadget_to_dwc(g) ((g)->dwc)
#define cpu_to_le16(x) (x)
#define dwc3_readl(dwc, reg) ((dwc)->value)
#define dwc3_writel(dwc, reg, v) do { (dwc)->writes++; (dwc)->value = (v); } while (0)

#include "usb-link-under-test.h"

static void connect(struct dwc3 *dwc, int speed, int lanes, bool u1, bool u2)
{
	struct usb_gadget gadget = { dwc };
	struct usb_dcd_config_params params = {};
	bool ss = speed == DWC3_DSTS_SUPERSPEED || speed == DWC3_DSTS_SUPERSPEED_PLUS;

	dwc->speed = speed;
	dwc->writes = 0;
	dwc->value = BIT(28);
	dwc3_uke_configure_link_pm(dwc, speed, lanes);
	assert(!dwc->writes && dwc->value == BIT(28));
	assert(dwc->dis_u1_entry_quirk == !u1 && dwc->dis_u2_entry_quirk == !u2);
	dwc3_gadget_config_params(&gadget, &params);
	assert(params.bU1devExitLat == (u1 ? DWC3_DEFAULT_U1_DEV_EXIT_LAT : 0));
	assert(params.bU2DevExitLat == (u2 ? DWC3_DEFAULT_U2_DEV_EXIT_LAT : 0));
	assert(dwc3_ep0_handle_u1(dwc, USB_STATE_ADDRESS, 1) == -EINVAL);
	assert(dwc3_ep0_handle_u2(dwc, USB_STATE_ADDRESS, 1) == -EINVAL);
	assert(dwc3_ep0_handle_u1(dwc, USB_STATE_CONFIGURED, 1) == (ss && u1 ? 0 : -EINVAL));
	assert(dwc3_ep0_handle_u2(dwc, USB_STATE_CONFIGURED, 1) == (ss && u2 ? 0 : -EINVAL));
	assert(dwc->writes == (unsigned int)(ss && u1) + (ss && u2));
	assert(dwc->value == (BIT(28) | (ss && u1 ? DWC3_DCTL_INITU1ENA : 0) |
			      (ss && u2 ? DWC3_DCTL_INITU2ENA : 0)));
	assert(dwc3_ep0_handle_u1(dwc, USB_STATE_CONFIGURED, 0) == (ss ? 0 : -EINVAL));
	assert(dwc3_ep0_handle_u2(dwc, USB_STATE_CONFIGURED, 0) == (ss ? 0 : -EINVAL));
	assert(dwc->value == BIT(28));
}

int main(void)
{
	const int speeds[] = { DWC3_DSTS_SUPERSPEED, DWC3_DSTS_SUPERSPEED_PLUS,
			       DWC3_DSTS_HIGHSPEED, DWC3_DSTS_FULLSPEED };
	unsigned int count = 0;

	assert(!uke_ss_link_pm);
	for (int mask = 0; mask < 128; mask++) {
		struct device dev = { .of_node = mask & 4 };
		struct dwc3 dwc = {
			.dev = &dev,
			.dr_mode = mask & 8 ? USB_DR_MODE_OTG : 0,
			.maximum_speed = mask & 16 ? USB_SPEED_SUPER : 0,
			.dis_u1_entry_quirk = mask & 32, .dis_u2_entry_quirk = mask & 64,
		};
		bool selected = (mask & 31) == 31;

		uke_ss_link_pm = mask & 1;
		uke = mask & 2;
		for (int lanes = 1; lanes <= 2; lanes++) {
			for (int i = 0; i < 4; i++) {
				bool eligible = !i && lanes == 1;

				connect(&dwc, speeds[i], lanes, selected ? eligible : !(mask & 32),
					selected ? eligible : !(mask & 64));
				++count;
			}
		}
		connect(&dwc, DWC3_DSTS_SUPERSPEED, 1, selected || !(mask & 32),
			selected || !(mask & 64));
		++count;
	}
	printf("PASS DWC3 U1/U2 policy, descriptor and EP0 requests over %u connections\n", count);
	return 0;
}
