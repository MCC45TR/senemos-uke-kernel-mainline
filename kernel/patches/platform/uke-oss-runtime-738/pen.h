// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef int pm_message_t;
#define HID_INPUT_REPORT 0
#define HID_CONNECT_DEFAULT 1
#define HID_QUIRK_INPUT_PER_APP 1
#define BUS_BLUETOOTH 5
#define HID_MAIN_ITEM_CONSTANT 1
#define HID_MAIN_ITEM_RELATIVE 4
#define HID_USAGE_PAGE 0xffff0000U
#define HID_UP_MSVENDOR 0xff000000U
#define EV_MSC 4
#define MSC_RAW 3
#define ABS_PRESSURE 24
#define get_unaligned_le16(d) ((d)[0] | (d)[1] << 8)
struct hid_device_id { unsigned id; };
struct hid_usage { unsigned hid; };
struct hid_field {
	unsigned maxusage, report_offset, flags, report_size, report_count;
	struct hid_usage *usage;
};
struct hid_report {
	unsigned type, id, size, maxfield;
	struct hid_field *field[1];
};
struct hid_device {
	unsigned bus, vendor, product, version, quirks;
	char *phys;
	int dev;
	struct { struct hid_report *report_id_hash[256]; } report_enum[1];
	struct input_dev *data;
};
struct input_dev {
	const char *name, *phys;
	struct { void *parent; } dev;
	struct { unsigned bustype, vendor, product, version; } id;
	struct xiaomi_focus *hdev;
	int (*open)(struct input_dev *);
	void (*close)(struct input_dev *);
};
#define hid_get_drvdata(d) ((d)->data)
#define hid_set_drvdata(d, v) ((d)->data = (v))
#define input_get_drvdata(d) ((d)->hdev)
#define input_set_drvdata(d, v) ((d)->hdev = (v))
#define hid_report_len(r) (((r)->size + 7) / 8 + !!(r)->id)
static void *memory;
static int fail, registered, started, opened, raw, last, syncs;
static int hid_parse(struct hid_device *d) { return fail == 1 ? -EINVAL : 0; }
static int hid_hw_start(struct hid_device *d, int mask)
{
	assert(mask == HID_CONNECT_DEFAULT && !started);
	if (fail == 2)
		return -EIO;
	started++;
	return 0;
}
static void hid_hw_stop(struct hid_device *d)
{
	assert(started == 1 && !opened && !registered);
	started--;
	free(memory);
	memory = NULL;
}
static int hid_hw_open(struct hid_device *d)
{
	assert(d && started && !opened);
	if (fail == 5)
		return -EIO;
	opened++;
	return 0;
}
static void hid_hw_close(struct hid_device *d)
{
	assert(d && started && opened == 1);
	opened--;
}
static struct input_dev *input_allocate_device(void)
{
	return fail == 3 ? NULL : calloc(1, sizeof(struct input_dev));
}
static void input_set_abs_params(struct input_dev *d, int axis, int low, int high, int f, int flat)
{
	assert(d && axis == ABS_PRESSURE && !low && high == 8191 && !f && !flat);
}
static void input_set_capability(struct input_dev *d, int type, int code)
{
	assert(d && type == EV_MSC && code == MSC_RAW);
}
static int input_register_device(struct input_dev *d)
{
	assert(d->hdev && d->open && d->close && !registered);
	if (fail == 4)
		return -ENOMEM;
	registered++;
	return 0;
}
#define input_free_device(d) free(d)
static void input_unregister_device(struct input_dev *d)
{
	assert(registered == 1);
	if (opened)
		d->close(d);
	registered--;
	free(d);
}
static void input_event(struct input_dev *d, int type, int code, int value)
{
	assert(d && registered && type == EV_MSC && code == MSC_RAW && value >= 0 && value <= 8191);
	raw++;
}
static void input_report_abs(struct input_dev *d, int axis, int value)
{
	assert(d && registered && axis == ABS_PRESSURE);
	last = value;
}
static void input_sync(struct input_dev *d) { syncs++; }
typedef int spinlock_t;
#define spin_lock_init(p) (*(p) = 0)
#define spin_lock_irqsave(p, flags) do { assert(!*(p)); *(p) = 1; flags = 1; } while (0)
#define spin_unlock_irqrestore(p, flags) do { assert(*(p) && flags); *(p) = 0; } while (0)
#define GFP_KERNEL 0
static void *devm_kzalloc(int *dev, size_t size, int flags)
{
	assert(!memory);
	if (fail == 6)
		return NULL;
	return memory = calloc(1, size);
}
