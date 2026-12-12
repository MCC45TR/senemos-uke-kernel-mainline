// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

#define NVT_UKE_FRAME_SIZE 5432
#define NVT_UKE_STALE_INPUT_MS 100

struct nvt_uke_frame { u16 counter; u8 scan_mode; const u8 *matrix_le; };
struct nvt_uke_touch {
	unsigned int watchdog, recovery_budget, boot_work, state_lock;
	unsigned int checksum_retries, checksum_recovered, checksum_second_reads, io_errors, recovery_attempts;
	unsigned int last_progress, frame_counter, io;
	bool booted, firmware_ready, frame_counter_valid, idle_reset;
	bool panel_ready, suspended, removed, fault;
	u8 frame[NVT_UKE_FRAME_SIZE];
	struct { int dev; } *spi;
};

static unsigned long jiffies;
static unsigned int reads, published, released, queued;
static int read_result[3], packets[3], marker, published_result;
static const unsigned int system_long_wq;

static u16 get_unaligned_le16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 get_unaligned_le32(const u8 *p)
{
	return get_unaligned_le16(p) | (u32)get_unaligned_le16(p + 2) << 16;
}

#include "decode.inc"

static int nvt_ready(struct nvt_uke_touch *t)
{
	return t->suspended ? -ESHUTDOWN : 0;
}

static int nvt_uke_read_frame(const unsigned int *io, u8 *data)
{
	unsigned int idx = reads++;
	u8 *h = data + 256;

	(void)io;
	assert(idx < 3);
	if (read_result[idx])
		return read_result[idx];
	memset(data, 0, NVT_UKE_FRAME_SIZE);
	if (packets[idx] == 3) {
		memset(data, 0xfd, 6);
		return 0;
	}
	h[0] = packets[idx] == 2 ? 0 : 0xa5;
	h[1] = 0x61;
	h[2] = 7;
	h[8] = 0xbf;
	h[9] = 0x04;
	h[12] = h[13] = 0xff;
	h[16] = 0x40;
	h[17] = 0xfb;
	h[18] = h[19] = 0xff;
	h[24] = 2;
	h[48] = 60;
	h[49] = 40;
	h[56] = 3;
	/* Balance the nonzero header fields covered by the payload checksum. */
	h[80] = packets[idx] == 1 ? 0xc0 : 0xbf;
	h[81] = 0xd7;
	return 0;
}

static int nvt_uke_watchdog(u8 *data, size_t size, unsigned int *count)
{
	assert(size == NVT_UKE_FRAME_SIZE);
	if (data[0] == 0xfd)
		(*count)++;
	return marker;
}

static void nvt_fault(struct nvt_uke_touch *t) { t->fault = true; }
static void nvt_release_contacts(struct nvt_uke_touch *t) { (void)t; released++; }
static void nvt_publish_contacts(struct nvt_uke_touch *t, const struct nvt_uke_frame *f, int err)
{
	(void)t;
	if (!err)
		assert(f->counter == 7);
	published++;
	published_result = err;
}

#define msecs_to_jiffies(ms) (ms)
#define time_after_eq(a, b) ((a) >= (b))
#define spin_lock_irqsave(lock, flags) do { (void)(lock); (flags) = 0; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { (void)(lock); (void)(flags); } while (0)
#define dev_warn_ratelimited(dev, fmt, err, recovery) do { (void)(err); (void)(recovery); } while (0)
#define queue_work(wq, work) do { (void)(wq); (void)(work); queued++; } while (0)

#include "read-scan.inc"

static void reset(struct nvt_uke_touch *t)
{
	memset(t, 0, sizeof(*t));
	t->booted = true;
	t->firmware_ready = true;
	t->panel_ready = true;
	t->recovery_budget = 1;
	memset(read_result, 0, sizeof(read_result));
	memset(packets, 0, sizeof(packets));
	reads = published = released = queued = 0;
	marker = published_result = 0;
}

int main(void)
{
	struct nvt_uke_touch t;

	reset(&t);
	nvt_read_contacts(&t);
	assert(reads == 1 && published == 1 && published_result == 0);

	reset(&t);
	packets[0] = 1;
	nvt_read_contacts(&t);
	assert(reads == 2 && t.checksum_retries == 1 && t.checksum_recovered == 1);
	assert(published == 1 && published_result == 0 && !queued);

	reset(&t);
	packets[0] = packets[1] = 1;
	nvt_read_contacts(&t);
	assert(reads == 3 && t.checksum_second_reads == 1 && t.checksum_recovered == 1);
	assert(published == 1 && !published_result && !queued);

	reset(&t);
	packets[0] = packets[1] = 1;
	read_result[2] = -ESHUTDOWN;
	nvt_read_contacts(&t);
	assert(reads == 3 && !published && !queued && !t.io_errors);

	reset(&t);
	packets[0] = packets[1] = packets[2] = 1;
	nvt_read_contacts(&t);
	assert(reads == 3 && t.checksum_retries == 1 && !t.checksum_recovered);
	assert(published == 1 && published_result == -EILSEQ && !queued);

	reset(&t);
	packets[0] = 2;
	nvt_read_contacts(&t);
	assert(reads == 1 && !t.checksum_retries && published_result == -EBADMSG);

	reset(&t);
	packets[0] = 1;
	t.frame_counter = 7;
	t.frame_counter_valid = true;
	nvt_read_contacts(&t);
	assert(reads == 2 && t.checksum_recovered == 1 && !published);

	reset(&t);
	packets[0] = 1;
	marker = 0xfe;
	nvt_read_contacts(&t);
	assert(reads == 1 && !t.checksum_retries && !published && released == 1 && queued == 1);

	reset(&t);
	packets[0] = 1;
	packets[1] = 3;
	nvt_read_contacts(&t);
	assert(reads == 2 && t.watchdog == 1);
	assert(published == 1 && published_result == -EBADMSG && !queued);

	reset(&t);
	packets[0] = 1;
	read_result[1] = -ESHUTDOWN;
	nvt_read_contacts(&t);
	assert(reads == 2 && !queued && !published && t.booted && !t.io_errors);

	reset(&t);
	packets[0] = 1;
	read_result[1] = -EIO;
	nvt_read_contacts(&t);
	assert(reads == 2 && !published && t.io_errors == 1 && t.recovery_attempts == 1);
	assert(queued == 1 && !t.booted && !t.recovery_budget);

	puts("NT36532 checksum retry, duplicate scan, watchdog and I/O failure checks passed");
	return 0;
}
