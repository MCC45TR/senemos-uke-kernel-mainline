// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint32_t u32, __le32;
typedef uint64_t u64;
#define BIT(n) (1UL << (n))
#define GFP_KERNEL 0
#define unused __attribute__((unused))
#define module_rpmsg_driver(driver) static const void *const unused driver_reference = &(driver)
#define MODULE_DESCRIPTION(name)
#define MODULE_LICENSE(name)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define msecs_to_jiffies(ms) (ms)

static bool uke_board = true;
static int blocking_sends, nonblocking_sends, raw_lines, scheduled;
static int send_result;
static int lock_depth;
typedef unsigned int atomic64_t;
#define ATOMIC64_INIT(value) (value)
static u64 atomic64_inc_return(atomic64_t *value) { return ++*value; }
static bool of_machine_is_compatible(const char *board)
{
	assert(!strcmp(board, "xiaomi,uke"));
	return uke_board;
}
struct device;
struct device_attribute {
	unsigned int mode;
	ssize_t (*show)(struct device *, struct device_attribute *, char *);
};
#define DEVICE_ATTR(name, mode, read, write) \
	struct device_attribute dev_attr_##name = { mode, read }
struct device {
	void *driver;
	void *allocation[2];
	unsigned int allocations;
	bool attribute;
};
struct rpmsg_device { struct device dev; void *ept; };
struct rpmsg_device_id { char name[32]; };
struct rpmsg_driver {
	int (*probe)(struct rpmsg_device *);
	void (*remove)(struct rpmsg_device *);
	int (*callback)(struct rpmsg_device *, void *, int, void *, u32);
	const struct rpmsg_device_id *id_table;
	struct { const char *name; } drv;
};
struct mutex { bool held; };
typedef struct { bool held; } spinlock_t;
struct completion { bool done; };
static void mutex_init(struct mutex *lock) { lock->held = false; }
static bool mutex_trylock(struct mutex *lock)
{
	if (lock->held)
		return false;
	lock->held = true;
	return true;
}
static void mutex_unlock(struct mutex *lock)
{
	assert(lock->held);
	lock->held = false;
}
#define spin_lock_init(lock) ((lock)->held = false)
#define spin_lock_irqsave(lock, flags) do { \
	(flags) = 0; assert(!(lock)->held); (lock)->held = true; lock_depth++; \
} while (0)
#define spin_unlock_irqrestore(lock, flags) do { \
	assert((flags) == 0 && (lock)->held && lock_depth); (lock)->held = false; lock_depth--; \
} while (0)
static void init_completion(struct completion *done) { done->done = false; }
static void reinit_completion(struct completion *done) { done->done = false; }
static void complete(struct completion *done) { assert(lock_depth); done->done = true; }
static void complete_all(struct completion *done) { complete(done); }
static long wait_for_completion_interruptible_timeout(struct completion *done, long timeout);
static void *devm_kzalloc(struct device *dev, size_t size, int flags)
{
	assert(dev->allocations < 2);
	return dev->allocation[dev->allocations++] = calloc(1, size);
}
static void dev_set_drvdata(struct device *dev, void *data) { dev->driver = data; }
static void *dev_get_drvdata(struct device *dev) { return dev->driver; }
static int device_create_file(struct device *dev, struct device_attribute *attr)
{
	assert(attr->mode == 0400);
	dev->attribute = true;
	return 0;
}
static void device_remove_file(struct device *dev, struct device_attribute *attr)
{
	assert(dev->attribute && attr->mode == 0400);
	dev->attribute = false;
}
static int sysfs_emit(char *buf, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int sysfs_emit(char *buf, const char *fmt, ...)
{
	va_list args;
	int count;

	va_start(args, fmt);
	count = vsnprintf(buf, 4096, fmt, args);
	va_end(args);
	return count;
}
static __le32 cpu_to_le32(u32 value) { return value; }
static u32 get_unaligned_le32(const void *buf)
{
	const u8 *p = buf;

	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static int hex_to_bin(unsigned char ch)
{
	if (ch >= '0' && ch <= '9')
		return ch - '0';
	ch = tolower(ch);
	if (ch >= 'a' && ch <= 'f')
		return ch - 'a' + 10;
	return -1;
}
static char *strnstr(const char *haystack, const char *needle, size_t len)
{
	size_t width = strlen(needle);

	for (; len >= width && *haystack; haystack++, len--)
		if (!memcmp(haystack, needle, width))
			return (char *)haystack;
	return NULL;
}
struct work_struct { void (*function)(struct work_struct *); };
struct delayed_work { struct work_struct work; bool disabled; };
#define INIT_DELAYED_WORK(item, fn) ((item)->work.function = (fn))
static void schedule_delayed_work(struct delayed_work *work, int delay)
{
	assert(work->work.function && delay == 1000);
	scheduled++;
}
static void disable_delayed_work_sync(struct delayed_work *work) { work->disabled = true; }
#define dev_err(dev, ...) ((void)(dev))
#define trace_pmic_pdcharger_ulog_msg(line) do { assert(*(line)); raw_lines++; } while (0)
static int rpmsg_trysend(void *ept, void *data, int len);
static int rpmsg_send(void *ept, void *data, int len);

#include "driver-test.inc"

static struct rpmsg_device device;
static struct get_ulog_resp_msg response;
static const char metadata[] =
	"Warn: pe_vdm_cust_cmd_verified_ack_init: "
	"pe_vdm_cust_cmd_verified_ack_init.vdm_hdr =0x";

enum wait_behavior { VALID, EARLY, INVALID_THEN_VALID, TIMEOUT, INTERRUPTED, REMOVE };
static enum wait_behavior behavior;
static int deliver(void);

static void check_request(void *ept, const void *data, int len)
{
	const u8 expected[] = {10, 128, 0, 0, 1, 0, 0, 0, 24, 0, 0, 0, 0, 32, 0, 0};

	assert(ept == &device && len == sizeof(expected) && !lock_depth);
	assert(!memcmp(data, expected, sizeof(expected)));
}
static int rpmsg_trysend(void *ept, void *data, int len)
{
	check_request(ept, data, len);
	nonblocking_sends++;
	if (behavior == EARLY && !send_result)
		assert(!deliver());
	return send_result;
}
static int rpmsg_send(void *ept, void *data, int len)
{
	check_request(ept, data, len);
	blocking_sends++;
	return 0;
}
static int deliver(void)
{
	return pmic_pdcharger_ulog_rpmsg_callback(&device, &response, sizeof(response), NULL, 0);
}
static long wait_for_completion_interruptible_timeout(struct completion *done, long timeout)
{
	assert(!lock_depth && timeout == 2000);
	if (behavior == EARLY) {
		assert(done->done);
		return 1;
	}
	assert(!done->done);
	switch (behavior) {
	case EARLY:
		abort();
	case INVALID_THEN_VALID:
		response.hdr.opcode = 0x19;
		assert(deliver() == -EPROTO && !done->done);
		response.hdr.opcode = GET_CHG_ULOG_REQ;
		response.hdr.owner = 0;
		assert(deliver() == -EPROTO && !done->done);
		response.hdr.owner = MSG_OWNER_CHG_ULOG;
		response.hdr.type = 2;
		assert(deliver() == -EPROTO && !done->done);
		response.hdr.type = MSG_TYPE_REQ_RESP;
		assert(pmic_pdcharger_ulog_rpmsg_callback(&device, NULL, -1, NULL, 0) == -EPROTO);
		assert(pmic_pdcharger_ulog_rpmsg_callback(&device, &response, 12, NULL, 0) == -EPROTO);
		assert(!done->done);
		/* Fall through to an exact matching reply. */
		__attribute__((fallthrough));
	case VALID:
		assert(!deliver() && done->done);
		return 1;
	case TIMEOUT:
		return 0;
	case INTERRUPTED:
		return -EINTR;
	case REMOVE:
		pmic_pdcharger_ulog_rpmsg_remove(&device);
		assert(done->done);
		return 1;
	}
	abort();
}
static void reset_frame(void)
{
	memset(&response, 0, sizeof(response));
	response.hdr.owner = MSG_OWNER_CHG_ULOG;
	response.hdr.type = MSG_TYPE_REQ_RESP;
	response.hdr.opcode = GET_CHG_ULOG_REQ;
}
static ssize_t read_metadata(char *buf)
{
	return uke_mifc_peer_log_show(&device.dev, &dev_attr_uke_mifc_peer_log, buf);
}
static void free_device(void)
{
	for (unsigned int i = 0; i < device.dev.allocations; i++)
		free(device.dev.allocation[i]);
	memset(&device, 0, sizeof(device));
	device.ept = &device;
}

int main(void)
{
	struct pmic_pdcharger_ulog *probe;
	char output[4096];
	ssize_t ret;
	int sent;

	assert(pmic_pdcharger_ulog_rpmsg_callback(&device, NULL, 0, NULL, 0) == -ENODEV);
	device.ept = &device;
	assert(!pmic_pdcharger_ulog_rpmsg_probe(&device) && device.dev.attribute);
	assert(nonblocking_sends == 0 && blocking_sends == 0 && !scheduled && !raw_lines);
	probe = device.dev.driver;
	assert(mutex_trylock(&probe->peer->request_lock));
	assert(read_metadata(output) == -EBUSY && nonblocking_sends == 0);
	mutex_unlock(&probe->peer->request_lock);
	reset_frame();
	assert(!deliver()); /* A valid but unsolicited envelope is ignored. */

	snprintf((char *)response.buf, sizeof(response.buf),
		 "%s27170006 NumberOfDataObject=2\r\n"
		 "%s27178006 NumberOfDataObject=1\n"
		 "%s12340006 NumberOfDataObject=1\n"
		 "%s27170006 NumberOfDataObject=0\n"
		 "%s271700066 NumberOfDataObject=2\n"
		 "opaque_fixture_payload_must_not_be_emitted\n"
		 "%s27170006 NumberOfDataObject=2",
		 metadata, metadata, metadata, metadata, metadata, metadata);
	behavior = INVALID_THEN_VALID;
	ret = read_metadata(output);
	assert(ret > 0);
	assert(strstr(output, "schema=1 instance=1 receipt=1 "));
	assert(strstr(output, "reply_nul=1 partial_line=1 complete_lines=6 metadata_records=3 xiaomi_cmd6_records=1\n"));
	assert(!strstr(output, "27170006") && !strstr(output, "opaque_fixture"));
	assert(!scheduled && !raw_lines);

	behavior = TIMEOUT;
	assert(read_metadata(output) == -ETIMEDOUT);
	sent = nonblocking_sends;
	assert(read_metadata(output) == -EAGAIN && nonblocking_sends == sent);
	response.hdr.type = 2;
	assert(deliver() == -EPROTO);
	assert(read_metadata(output) == -EAGAIN && nonblocking_sends == sent);
	response.hdr.type = MSG_TYPE_REQ_RESP;
	assert(!deliver()); /* Discard the valid reply to the old request. */
	behavior = EARLY;
	reset_frame();
	assert(read_metadata(output) > 0);
	assert(strstr(output, "receipt=2 payload_bytes=0 reply_nul=1 partial_line=0"));
	assert(strstr(output, "metadata_records=0 xiaomi_cmd6_records=0"));

	send_result = -EBUSY;
	assert(read_metadata(output) == -EBUSY);
	send_result = 0;
	behavior = INTERRUPTED;
	assert(read_metadata(output) == -EINTR);
	assert(read_metadata(output) == -EAGAIN);
	assert(!deliver());

	memset(response.buf, 'X', sizeof(response.buf));
	behavior = VALID;
	assert(read_metadata(output) > 0);
	assert(strstr(output, "receipt=3 payload_bytes=8192 reply_nul=0 partial_line=1"));
	behavior = REMOVE;
	assert(read_metadata(output) == -ENODEV && !device.dev.attribute);
	assert(read_metadata(output) == -ENODEV);
	free_device();

	assert(!pmic_pdcharger_ulog_rpmsg_probe(&device));
	behavior = VALID;
	reset_frame();
	assert(read_metadata(output) > 0 && strstr(output, "instance=2 receipt=1 "));
	pmic_pdcharger_ulog_rpmsg_remove(&device);
	free_device();
	uke_board = false;
	assert(!pmic_pdcharger_ulog_rpmsg_probe(&device) && !device.dev.attribute);
	assert(blocking_sends == 1);
	strcpy((char *)response.buf, "fixture\n");
	assert(!deliver() && scheduled == 1 && raw_lines == 1);
	pmic_pdcharger_ulog_rpmsg_remove(&device);
	assert(((struct pmic_pdcharger_ulog *)device.dev.driver)->ulog_work.disabled);
	free_device();
	puts("Exact driver fixture passed demand-only admission, reply validation, redaction, late-reply drain, removal and generic compatibility.");
}
