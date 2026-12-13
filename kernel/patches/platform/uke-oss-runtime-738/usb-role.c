// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual DWC3 role worker and observer with no hardware I/O. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
enum usb_role { USB_ROLE_NONE, USB_ROLE_HOST, USB_ROLE_DEVICE };
enum phy_mode { PHY_MODE_USB_HOST, PHY_MODE_USB_DEVICE };
enum { DWC3_GCTL_PRTCAP_HOST = 1, DWC3_GCTL_PRTCAP_DEVICE, DWC3_GCTL_PRTCAP_OTG };
enum { DWC3_OTG_ROLE_IDLE, DWC3_GCTL, DWC3_GUCTL3, USB_DR_MODE_HOST };
#define DWC3_GCTL_CORESOFTRESET (1U << 11)
#define DWC3_GUCTL3_SPLITDISABLE (1U << 14)
#define DWC3_IP_IS(ip) false
#define DWC3_VER_IS_PRIOR(ip, rev) false
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define smp_load_acquire(x) __atomic_load_n(x, __ATOMIC_ACQUIRE)
#define smp_store_release(x, y) __atomic_store_n(x, y, __ATOMIC_RELEASE)
#define work_to_dwc(work) ((work)->dwc)
#define usb_role_switch_get_drvdata(sw) ((sw)->dwc)
#define mutex_lock(x) assert(!(*(x))++)
#define mutex_unlock(x) assert(!--(*(x)))
#define spin_lock_irqsave(x, flags) do { (flags) = 0; assert(!(*(x))++); } while (0)
#define spin_unlock_irqrestore(x, flags) do { assert(!(flags) && !--(*(x))); } while (0)
#define of_device_is_compatible(node, name) (node)
#define dev_err(dev, ...) ((void)(dev))
#define dwc3_readl(dwc, reg) 0U
#define dwc3_writel(dwc, offset, value) ((void)(value))
#define msleep(ms) assert(0)
#define otg_set_vbus(otg, enable) assert(0)
#define dwc3_otg_exit(dwc) assert(0)
#define dwc3_otg_update(dwc, init) assert(0)
#define dwc3_otg_init(dwc) assert(0)
#define dwc3_set_prtcap(dwc, mode, flag) ((dwc)->current_dr_role = (mode))
#define dwc3_pre_set_role(dwc, role) assert((role) == USB_ROLE_NONE)

struct device { bool of_node; int resume, refs; };
struct dwc3 {
	struct device *dev;
	u32 desired_dr_role, current_dr_role, uke_completed_role;
	int mutex, lock, desired_otg_role, current_otg_role, role_switch_default_mode;
	int uke_role_error, num_usb2_ports, num_usb3_ports;
	bool edev, dis_split_quirk, usb2_phy;
	int usb2_generic_phy[1], usb3_generic_phy[1];
};
struct work_struct { struct dwc3 *dwc; };
struct usb_role_switch { struct dwc3 *dwc; };

static int starts, stops, active, reset_error, start_error, buffers;
static enum usb_role at_stop;
static enum usb_role dwc3_usb_role_switch_get(struct usb_role_switch *sw);

static enum usb_role observe(struct dwc3 *dwc)
{
	struct usb_role_switch sw = { dwc };

	return dwc3_usb_role_switch_get(&sw);
}

static int pm_runtime_get_sync(struct device *dev)
{
	assert(!dev->refs++);
	return dev->resume;
}

static void pm_runtime_put_autosuspend(struct device *dev)
{
	assert(!--dev->refs);
}

static int start(struct dwc3 *dwc)
{
	if (dwc->dev->of_node)
		assert(observe(dwc) == USB_ROLE_NONE);
	assert(!active);
	starts++;
	if (!start_error)
		active = dwc->current_dr_role;
	return start_error;
}

static void stop(struct dwc3 *dwc)
{
	at_stop = observe(dwc);
	assert(active && (u32)active == dwc->current_dr_role);
	stops++;
	active = 0;
}

#define dwc3_host_init(dwc) start(dwc)
#define dwc3_host_exit(dwc) stop(dwc)
#define dwc3_gadget_init(dwc) start(dwc)
#define dwc3_gadget_exit(dwc) stop(dwc)
#define dwc3_event_buffers_setup(dwc) assert(!buffers++)
#define dwc3_event_buffers_cleanup(dwc) assert(!--buffers)
#define dwc3_core_soft_reset(dwc) (reset_error)
static int phy_set_mode(int error, enum phy_mode mode)
{
	assert(mode == PHY_MODE_USB_HOST || mode == PHY_MODE_USB_DEVICE);
	return error;
}

#include "usb-under-test.h"

static void request(struct dwc3 *dwc, u32 mode, int pm, enum usb_role expected)
{
	struct work_struct work = { dwc };

	dwc->dev->resume = pm;
	dwc->desired_dr_role = mode;
	__dwc3_set_mode(&work);
	assert(!dwc->dev->refs && !dwc->mutex && !dwc->lock);
	assert(observe(dwc) == expected);
	if (expected && dwc->dev->of_node)
		assert(!dwc->uke_role_error && active == (int)expected);
}

static void run(u32 role, int resume)
{
	struct device dev = { .of_node = true };
	struct dwc3 dwc = { .dev = &dev, .num_usb2_ports = 1, .num_usb3_ports = 1 };
	u32 other = role == USB_ROLE_HOST ? USB_ROLE_DEVICE : USB_ROLE_HOST;

	starts = stops = active = buffers = 0;
	request(&dwc, role, -EIO, USB_ROLE_NONE);
	assert(!starts && !stops && dwc.uke_role_error == -EIO);
	request(&dwc, role, resume, role);
	request(&dwc, other, -EIO, USB_ROLE_NONE);
	request(&dwc, role, -ETIMEDOUT, USB_ROLE_NONE);
	assert(dwc.uke_role_error == -ETIMEDOUT);
	request(&dwc, role, resume, role);
	assert(starts == 1 && !stops);
	request(&dwc, role, -EAGAIN, USB_ROLE_NONE);
	request(&dwc, other, resume, other);
	assert(starts == 2 && stops == 1 && at_stop == USB_ROLE_NONE);
	request(&dwc, role, resume, role);
	assert(starts == 3 && stops == 2 && at_stop == USB_ROLE_NONE);

	for (int failure = 0; failure < 4; failure++) {
		if (failure == 3 && other != USB_ROLE_DEVICE)
			continue;
		int *faults[] = { &dwc.usb2_generic_phy[0], &dwc.usb3_generic_phy[0],
				  &start_error, &reset_error };

		*faults[failure] = -EIO;
		request(&dwc, other, resume, USB_ROLE_NONE);
		assert(!dwc.current_dr_role && !active && !buffers && dwc.uke_role_error == -EIO);
		*faults[failure] = 0;
		request(&dwc, other, -EAGAIN, USB_ROLE_NONE);
		request(&dwc, other, resume, other);
		request(&dwc, role, resume, role);
	}
}

static void check_unconfirmed(void)
{
	struct device dev = { .of_node = true };
	struct dwc3 dwc = {
		.dev = &dev, .current_dr_role = DWC3_GCTL_PRTCAP_HOST,
		.uke_role_error = -EIO,
	};

	/* A programmed port capability alone does not prove initialization. */
	request(&dwc, USB_ROLE_HOST, 0, USB_ROLE_NONE);
	assert(dwc.uke_role_error == -EIO);
	dwc.uke_completed_role = USB_ROLE_DEVICE;
	request(&dwc, USB_ROLE_HOST, 1, USB_ROLE_NONE);
	assert(dwc.uke_role_error == -EIO);
	assert(dwc3_uke_usb_role(DWC3_GCTL_PRTCAP_OTG) == USB_ROLE_NONE);
}

int main(void)
{
	check_unconfirmed();
	for (int resume = 0; resume <= 1; resume++) {
		run(USB_ROLE_HOST, resume);
		run(USB_ROLE_DEVICE, resume);
	}
	/* No Uke-specific observer gating on a generic dual-role controller. */
	struct device dev = {};
	struct dwc3 generic = { .dev = &dev, .uke_role_error = -EIO };

	active = buffers = 0;
	request(&generic, USB_ROLE_HOST, 1, USB_ROLE_HOST);
	request(&generic, USB_ROLE_DEVICE, 0, USB_ROLE_DEVICE);
	puts("PASS DWC3 role recovery, repeated PM errors, teardown, PHY and init failures");
	return 0;
}
