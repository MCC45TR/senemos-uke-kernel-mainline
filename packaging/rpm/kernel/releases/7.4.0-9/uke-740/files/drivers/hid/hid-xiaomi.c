// SPDX-License-Identifier: GPL-2.0
/*
 * HID support for the Xiaomi Mi Silent Mouse and Focus Pen
 *
 * Copyright (c) 2021 Ilya Skriblovsky
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/hid.h>
#include <linux/input.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/unaligned.h>

#include "hid-ids.h"

/* Fixed Mi Silent Mouse report descriptor */
/* Button's Usage Maximum changed from 3 to 5 to make side buttons work */
#define MI_SILENT_MOUSE_ORIG_RDESC_LENGTH   87
static const __u8 mi_silent_mouse_rdesc_fixed[] = {
	0x05, 0x01,         /*  Usage Page (Desktop),               */
	0x09, 0x02,         /*  Usage (Mouse),                      */
	0xA1, 0x01,         /*  Collection (Application),           */
	0x85, 0x03,         /*      Report ID (3),                  */
	0x09, 0x01,         /*      Usage (Pointer),                */
	0xA1, 0x00,         /*      Collection (Physical),          */
	0x05, 0x09,         /*          Usage Page (Button),        */
	0x19, 0x01,         /*          Usage Minimum (01h),        */
	0x29, 0x05, /* X */ /*          Usage Maximum (05h),        */
	0x15, 0x00,         /*          Logical Minimum (0),        */
	0x25, 0x01,         /*          Logical Maximum (1),        */
	0x75, 0x01,         /*          Report Size (1),            */
	0x95, 0x05,         /*          Report Count (5),           */
	0x81, 0x02,         /*          Input (Variable),           */
	0x75, 0x03,         /*          Report Size (3),            */
	0x95, 0x01,         /*          Report Count (1),           */
	0x81, 0x01,         /*          Input (Constant),           */
	0x05, 0x01,         /*          Usage Page (Desktop),       */
	0x09, 0x30,         /*          Usage (X),                  */
	0x09, 0x31,         /*          Usage (Y),                  */
	0x15, 0x81,         /*          Logical Minimum (-127),     */
	0x25, 0x7F,         /*          Logical Maximum (127),      */
	0x75, 0x08,         /*          Report Size (8),            */
	0x95, 0x02,         /*          Report Count (2),           */
	0x81, 0x06,         /*          Input (Variable, Relative), */
	0x09, 0x38,         /*          Usage (Wheel),              */
	0x15, 0x81,         /*          Logical Minimum (-127),     */
	0x25, 0x7F,         /*          Logical Maximum (127),      */
	0x75, 0x08,         /*          Report Size (8),            */
	0x95, 0x01,         /*          Report Count (1),           */
	0x81, 0x06,         /*          Input (Variable, Relative), */
	0xC0,               /*      End Collection,                 */
	0xC0,               /*  End Collection,                     */
	0x06, 0x01, 0xFF,   /*  Usage Page (FF01h),                 */
	0x09, 0x01,         /*  Usage (01h),                        */
	0xA1, 0x01,         /*  Collection (Application),           */
	0x85, 0x05,         /*      Report ID (5),                  */
	0x09, 0x05,         /*      Usage (05h),                    */
	0x15, 0x00,         /*      Logical Minimum (0),            */
	0x26, 0xFF, 0x00,   /*      Logical Maximum (255),          */
	0x75, 0x08,         /*      Report Size (8),                */
	0x95, 0x04,         /*      Report Count (4),               */
	0xB1, 0x02,         /*      Feature (Variable),             */
	0xC0                /*  End Collection                      */
};

static const __u8 *xiaomi_report_fixup(struct hid_device *hdev, __u8 *rdesc,
				       unsigned int *rsize)
{
	switch (hdev->product) {
	case USB_DEVICE_ID_MI_SILENT_MOUSE:
		if (*rsize == MI_SILENT_MOUSE_ORIG_RDESC_LENGTH) {
			hid_info(hdev, "fixing up Mi Silent Mouse report descriptor\n");
			*rsize = sizeof(mi_silent_mouse_rdesc_fixed);
			return mi_silent_mouse_rdesc_fixed;
		}
		break;
	}
	return rdesc;
}

#define XIAOMI_FOCUS_VENDOR	0x0022
#define XIAOMI_FOCUS_PRODUCT	0x4d80
#define XIAOMI_FOCUS_REPORT	5
#define XIAOMI_FOCUS_MAX	8191

struct xiaomi_focus {
	struct hid_device *hdev;
	spinlock_t lock;
	bool opened;
	bool suspended;
};

static bool xiaomi_focus_pen(const struct hid_device *hdev)
{
	return hdev->bus == BUS_BLUETOOTH && hdev->vendor == XIAOMI_FOCUS_VENDOR &&
	       hdev->product == XIAOMI_FOCUS_PRODUCT;
}

/* Leave standard digitizer usages, keyboard reports and hidraw to HID core. */
static bool xiaomi_focus_pressure_report(const struct hid_report *report)
{
	const struct hid_field *field;

	if (!report || report->type != HID_INPUT_REPORT ||
	    report->id != XIAOMI_FOCUS_REPORT || report->size < 16 || !report->maxfield)
		return false;
	field = report->field[0];
	return field->maxusage && !field->report_offset &&
	       !(field->flags & (HID_MAIN_ITEM_CONSTANT | HID_MAIN_ITEM_RELATIVE)) &&
	       ((field->report_size == 8 && field->report_count >= 2) ||
		(field->report_size == 16 && field->report_count)) &&
	       (field->usage[0].hid & HID_USAGE_PAGE) >= HID_UP_MSVENDOR;
}

static int xiaomi_focus_sample(struct hid_report *report, const u8 *data, int size)
{
	u16 pressure;

	if (!data || size < 3 || !xiaomi_focus_pressure_report(report) ||
	    data[0] != XIAOMI_FOCUS_REPORT || size != hid_report_len(report))
		return -EINVAL;
	pressure = get_unaligned_le16(data + 1);
	return pressure > XIAOMI_FOCUS_MAX ? -ERANGE : pressure;
}

static void xiaomi_focus_release(struct input_dev *input)
{
	input_report_abs(input, ABS_PRESSURE, 0);
	input_sync(input);
}

static int xiaomi_focus_open(struct input_dev *input)
{
	struct xiaomi_focus *focus = input_get_drvdata(input);
	unsigned long flags;
	int ret;

	ret = hid_hw_open(focus->hdev);
	if (ret)
		return ret;
	spin_lock_irqsave(&focus->lock, flags);
	focus->opened = true;
	spin_unlock_irqrestore(&focus->lock, flags);
	return 0;
}

static void xiaomi_focus_close(struct input_dev *input)
{
	struct xiaomi_focus *focus = input_get_drvdata(input);
	unsigned long flags;

	spin_lock_irqsave(&focus->lock, flags);
	focus->opened = false;
	xiaomi_focus_release(input);
	spin_unlock_irqrestore(&focus->lock, flags);
	hid_hw_close(focus->hdev);
}

static int xiaomi_focus_event(struct hid_device *hdev, struct hid_report *report,
			      u8 *data, int size)
{
	struct input_dev *input = hid_get_drvdata(hdev);
	struct xiaomi_focus *focus;
	unsigned long flags;
	int pressure;

	if (!input || !xiaomi_focus_pen(hdev) || report->type != HID_INPUT_REPORT ||
	    report->id != XIAOMI_FOCUS_REPORT)
		return 0;
	/* A hidraw or button client may keep the transport open. */
	focus = input_get_drvdata(input);
	spin_lock_irqsave(&focus->lock, flags);
	if (!focus->opened || focus->suspended)
		goto unlock;

	pressure = xiaomi_focus_sample(report, data, size);
	if (pressure < 0) {
		xiaomi_focus_release(input);
		goto unlock;
	}

	/* Keep repeated samples observable without inventing tool proximity. */
	input_event(input, EV_MSC, MSC_RAW, pressure);
	input_report_abs(input, ABS_PRESSURE, pressure);
	input_sync(input);
unlock:
	spin_unlock_irqrestore(&focus->lock, flags);
	return 0;
}

static int xiaomi_probe(struct hid_device *hdev, const struct hid_device_id *id)
{
	struct input_dev *input;
	struct xiaomi_focus *focus;
	struct hid_report *report;
	int ret;

	hid_set_drvdata(hdev, NULL);
	if (xiaomi_focus_pen(hdev))
		hdev->quirks |= HID_QUIRK_INPUT_PER_APP;
	ret = hid_parse(hdev);
	if (ret)
		return ret;
	ret = hid_hw_start(hdev, HID_CONNECT_DEFAULT);
	if (ret || !xiaomi_focus_pen(hdev))
		return ret;
	report = hdev->report_enum[HID_INPUT_REPORT].report_id_hash[XIAOMI_FOCUS_REPORT];
	if (!xiaomi_focus_pressure_report(report))
		return 0;

	focus = devm_kzalloc(&hdev->dev, sizeof(*focus), GFP_KERNEL);
	if (!focus) {
		ret = -ENOMEM;
		goto stop;
	}
	focus->hdev = hdev;
	spin_lock_init(&focus->lock);
	input = input_allocate_device();
	if (!input) {
		ret = -ENOMEM;
		goto stop;
	}
	input->name = "Xiaomi Focus Pen pressure";
	input->phys = hdev->phys;
	input->dev.parent = &hdev->dev;
	input->id.bustype = hdev->bus;
	input->id.vendor = hdev->vendor;
	input->id.product = hdev->product;
	input->id.version = hdev->version;
	input->open = xiaomi_focus_open;
	input->close = xiaomi_focus_close;
	input_set_drvdata(input, focus);
	input_set_capability(input, EV_MSC, MSC_RAW);
	input_set_abs_params(input, ABS_PRESSURE, 0, XIAOMI_FOCUS_MAX, 0, 0);
	ret = input_register_device(input);
	if (ret) {
		input_free_device(input);
		goto stop;
	}
	hid_set_drvdata(hdev, input);
	return 0;

stop:
	hid_hw_stop(hdev);
	return ret;
}

static int xiaomi_suspend(struct hid_device *hdev, pm_message_t message)
{
	struct input_dev *input = hid_get_drvdata(hdev);
	struct xiaomi_focus *focus;
	unsigned long flags;

	if (!input)
		return 0;
	focus = input_get_drvdata(input);
	spin_lock_irqsave(&focus->lock, flags);
	focus->suspended = true;
	xiaomi_focus_release(input);
	spin_unlock_irqrestore(&focus->lock, flags);
	return 0;
}

static int xiaomi_resume(struct hid_device *hdev)
{
	struct input_dev *input = hid_get_drvdata(hdev);
	struct xiaomi_focus *focus;
	unsigned long flags;

	if (!input)
		return 0;
	focus = input_get_drvdata(input);
	spin_lock_irqsave(&focus->lock, flags);
	xiaomi_focus_release(input);
	focus->suspended = false;
	spin_unlock_irqrestore(&focus->lock, flags);
	return 0;
}

static void xiaomi_remove(struct hid_device *hdev)
{
	struct input_dev *input = hid_get_drvdata(hdev);

	if (input) {
		hid_set_drvdata(hdev, NULL);
		xiaomi_focus_release(input);
		input_unregister_device(input);
	}
	hid_hw_stop(hdev);
}

static const struct hid_device_id xiaomi_devices[] = {
	{ HID_BLUETOOTH_DEVICE(XIAOMI_FOCUS_VENDOR, XIAOMI_FOCUS_PRODUCT) },
	{ HID_BLUETOOTH_DEVICE(USB_VENDOR_ID_XIAOMI, USB_DEVICE_ID_MI_SILENT_MOUSE) },
	{ }
};
MODULE_DEVICE_TABLE(hid, xiaomi_devices);

static struct hid_driver xiaomi_driver = {
	.name = "xiaomi",
	.id_table = xiaomi_devices,
	.probe = xiaomi_probe,
	.raw_event = xiaomi_focus_event,
	.suspend = xiaomi_suspend,
	.resume = xiaomi_resume,
	.reset_resume = xiaomi_resume,
	.remove = xiaomi_remove,
	.report_fixup = xiaomi_report_fixup,
};
module_hid_driver(xiaomi_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Ilya Skriblovsky <IlyaSkriblovsky@gmail.com>");
MODULE_DESCRIPTION("Xiaomi Mi Silent Mouse and Focus Pen pressure support");
