// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define __iomem
#define GENMASK(high, low) (((1UL << ((high) + 1)) - 1) & ~((1UL << (low)) - 1))
#define FIELD_GET(mask, value) (((value) & (mask)) >> __builtin_ctzl(mask))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define le32_to_cpu(x) (x)
#define memcpy_fromio memcpy
#define seq_puts(s, text) seq_printf(s, "%s", text)
#define seq_printf(s, ...) do { \
	size_t used = strlen((s)->text); \
	int len = snprintf((s)->text + used, sizeof((s)->text) - used, __VA_ARGS__); \
	assert(len >= 0 && (size_t)len < sizeof((s)->text) - used); \
} while (0)

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint32_t __le32;
typedef size_t resource_size_t;

struct mutex { int locked; };
struct qmp { int calls, error, move_table; };
struct seq_file {
	void *private;
	char text[1024];
};

static void mutex_lock(struct mutex *lock)
{
	assert(!lock->locked);
	lock->locked = 1;
}

static void mutex_unlock(struct mutex *lock)
{
	assert(lock->locked);
	lock->locked = 0;
}

static u32 readl(const void *source)
{
	u32 val;

	memcpy(&val, source, sizeof(val));
	return val;
}

static int qmp_send(struct qmp *qmp, const char *fmt, const char *command);

#include "votes.inc"

static union {
	u32 words[128];
	u8 bytes[512];
} window;
static struct qmp mailbox;
static struct ddr_stats_data ddr = {
	.base = window.bytes,
	.size = sizeof(window),
	.qmp = &mailbox,
};

static int qmp_send(struct qmp *qmp, const char *fmt, const char *command)
{
	int offset = qcom_ddr_vote_offset(&ddr, 0);
	u32 bandwidth[RPMH_V4_NUM_VOTERS] = {
		[0] = DDR_VOTE_ABSENT, [1] = DDR_VOTE_INVALID,
		[2] = (16383U << 14) | 1, [27] = (1U << 14) | 16383,
	};
	u8 levels[RPMH_V4_NUM_VOTERS] = { [1] = 255, [27] = 53 };

	assert(ddr.lock.locked);
	assert(qmp == &mailbox && !strcmp(fmt, "%s") && offset > 0);
	qmp->calls++;
	if (qmp->error)
		return qmp->error;
	if (qmp->move_table)
		window.words[1]++;
	if (!strcmp(command, "{class: ddr, res: drvs_ddr_votes}"))
		memcpy(window.bytes + offset, bandwidth, sizeof(bandwidth));
	else {
		assert(!strcmp(command, "{class: misc_debug, res: cx_vote}"));
		memcpy(window.bytes + offset, levels, sizeof(levels));
	}
	return 0;
}

int main(void)
{
	struct seq_file seq = { .private = &ddr };

	window.words[0] = DDR_STATS_MAGIC_KEY;
	window.words[1] = DDR_STATS_MAX_NUM_MODES;
	assert(qcom_ddr_votes_show(&seq, NULL) == 0);
	assert(strstr(seq.text, "DRV\tAB\tIB\n0\tabsent\tabsent\n1\tinvalid\tinvalid\n2\t16383\t1\n"));
	assert(strstr(seq.text, "27\t1\t16383\n"));
	assert(!ddr.lock.locked);
	seq.text[0] = '\0';
	assert(qcom_cx_votes_show(&seq, NULL) == 0);
	assert(strstr(seq.text, "DRV\tLevel\n0\t0\n1\t255\n"));
	assert(strstr(seq.text, "27\t53\n"));
	seq.text[0] = '\0';

	ddr.size = 8 + 20 * 16 + 28;
	assert(qcom_cx_votes_show(&seq, NULL) == 0);
	seq.text[0] = '\0';
	assert(qcom_ddr_votes_show(&seq, NULL) == -EPROTO);
	ddr.size = sizeof(window);
	window.words[1]++;
	assert(qcom_cx_votes_show(&seq, NULL) == -EPROTO);
	window.words[1] = 14;
	window.words[0] = 0;
	assert(qcom_ddr_votes_show(&seq, NULL) == -ENODATA);
	assert(mailbox.calls == 3 && !seq.text[0]);

	window.words[0] = DDR_STATS_MAGIC_KEY;
	mailbox.error = -ETIMEDOUT;
	assert(qcom_ddr_votes_show(&seq, NULL) == -ETIMEDOUT);
	assert(!ddr.lock.locked && !seq.text[0]);
	mailbox.error = 0;
	mailbox.move_table = 1;
	assert(qcom_cx_votes_show(&seq, NULL) == -EAGAIN);
	assert(!ddr.lock.locked && !seq.text[0]);
	puts("RPMh DDR and CX vote snapshots, decoding and firmware error paths passed.");
}
