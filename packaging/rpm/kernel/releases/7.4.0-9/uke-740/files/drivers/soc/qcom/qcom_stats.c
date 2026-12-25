// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2011-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022-2025, Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/bitfield.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/seq_file.h>
#include <linux/timekeeping.h>

#include <linux/soc/qcom/qcom_aoss.h>
#include <linux/soc/qcom/smem.h>
#include <clocksource/arm_arch_timer.h>

#define RPM_DYNAMIC_ADDR	0x14
#define RPM_DYNAMIC_ADDR_MASK	0xFFFF

#define DDR_STATS_MAGIC_KEY		0xA1157A75
#define DDR_STATS_MAX_NUM_MODES		20
#define DDR_STATS_MAGIC_KEY_ADDR	0x0
#define DDR_STATS_NUM_MODES_ADDR	0x4
#define DDR_STATS_ENTRY_START_ADDR	0x8

#define RPMH_V4_NUM_VOTERS		28
#define DDR_VOTE_ABSENT			0xdeaddead
#define DDR_VOTE_INVALID		0xffffdead
#define DDR_VOTE_AB_MASK		GENMASK(27, 14)
#define DDR_VOTE_IB_MASK		GENMASK(13, 0)

#define DDR_STATS_CP_IDX(data)		FIELD_GET(GENMASK(4, 0), data)
#define DDR_STATS_LPM_NAME(data)	FIELD_GET(GENMASK(7, 0), data)
#define DDR_STATS_TYPE(data)		FIELD_GET(GENMASK(15, 8), data)
#define DDR_STATS_FREQ(data)		FIELD_GET(GENMASK(31, 16), data)

struct subsystem_data {
	const char *name;
	u32 smem_item;
	u32 pid;
};

#define UKE_ADSP_SLEEP		606
#define UKE_ADSP_ISLAND_SLEEP	613

static const struct subsystem_data subsystems[] = {
	{ "modem", 605, 1 },
	{ "wpss", 605, 13 },
	{ "adsp", UKE_ADSP_SLEEP, 2 },
	{ "cdsp", 607, 5 },
	{ "cdsp1", 607, 12 },
	{ "gpdsp0", 607, 17 },
	{ "gpdsp1", 607, 18 },
	{ "soccp", 607, 19 },
	{ "dcp", 607, 22 },
	{ "slpi", 608, 3 },
	{ "gpu", 609, 0 },
	{ "display", 610, 0 },
	{ "adsp_island", UKE_ADSP_ISLAND_SLEEP, 2 },
	{ "slpi_island", 613, 3 },
	{ "apss", 631, QCOM_SMEM_HOST_ANY },
};

struct stats_config {
	size_t stats_offset;
	size_t ddr_stats_offset;
	size_t num_records;
	bool appended_stats_avail;
	bool dynamic_offset;
	bool subsystem_stats_in_smem;
	bool subsystem_stats_from_dt;
	bool ddr_votes;
};

struct ddr_stats_entry {
	u32 name;
	u32 count;
	u64 duration;
};

struct ddr_stats_data {
	void __iomem *base;
	resource_size_t size;
	struct qmp *qmp;
	struct mutex lock;
};

struct qcom_stats_data {
	struct dentry *root;
	struct ddr_stats_data ddr;
};

struct stats_data {
	bool appended_stats_avail;
	void __iomem *base;
};

struct sleep_stats {
	u32 stat_type;
	u32 count;
	u64 last_entered_at;
	u64 last_exited_at;
	u64 accumulated;
};

struct appended_stats {
	u32 client_votes;
	u32 reserved[3];
};

static int qcom_print_stats(struct seq_file *s, const struct sleep_stats *stat)
{
	u64 accumulated = stat->accumulated;
	u64 now = arch_timer_read_counter();

	if (now < stat->last_entered_at || now < stat->last_exited_at)
		return -EAGAIN;
	if (stat->last_entered_at > stat->last_exited_at &&
	    check_add_overflow(accumulated, now - stat->last_entered_at, &accumulated))
		return -EOVERFLOW;

	seq_printf(s, "Count: %u\n", stat->count);
	seq_printf(s, "Last Entered At: %llu\n", stat->last_entered_at);
	seq_printf(s, "Last Exited At: %llu\n", stat->last_exited_at);
	seq_printf(s, "Accumulated Duration: %llu\n", accumulated);
	return 0;
}

static void qcom_read_sleep_stats(const struct sleep_stats *src, struct sleep_stats *dst)
{
	dst->stat_type = READ_ONCE(src->stat_type);
	dst->count = READ_ONCE(src->count);
	dst->last_entered_at = READ_ONCE(src->last_entered_at);
	dst->last_exited_at = READ_ONCE(src->last_exited_at);
	dst->accumulated = READ_ONCE(src->accumulated);
}

static int qcom_subsystem_sleep_stats_show(struct seq_file *s, void *unused)
{
	struct subsystem_data *subsystem = s->private;
	struct sleep_stats first, second;
	const struct sleep_stats *stat;
	size_t size;
	int attempt;

	/* Items are allocated lazily, so lookup pointer each time. */
	stat = qcom_smem_get(subsystem->pid, subsystem->smem_item, &size);
	if (IS_ERR(stat))
		return 0;
	if (size < sizeof(*stat))
		return -EINVAL;

	/* Firmware can update SMEM while the subsystem enters or leaves sleep. */
	for (attempt = 0; attempt < 3; attempt++) {
		qcom_read_sleep_stats(stat, &first);
		/* Finish the first snapshot before rereading shared firmware data. */
		rmb();
		qcom_read_sleep_stats(stat, &second);
		if (!memcmp(&first, &second, sizeof(first)))
			return qcom_print_stats(s, &second);
	}
	return -EAGAIN;
}

static void qcom_read_soc_stats(const struct stats_data *d, struct sleep_stats *stat,
				u32 *votes)
{
	memcpy_fromio(stat, d->base, sizeof(*stat));
	if (d->appended_stats_avail)
		memcpy_fromio(votes, d->base + sizeof(*stat), sizeof(*votes));
}

static int qcom_soc_sleep_stats_show(struct seq_file *s, void *unused)
{
	const struct stats_data *d = s->private;
	struct sleep_stats first, second;
	u32 first_votes = 0, second_votes = 0;
	int attempt, ret;

	for (attempt = 0; attempt < 3; attempt++) {
		qcom_read_soc_stats(d, &first, &first_votes);
		/* Finish reading the record and optional votes before sampling again. */
		rmb();
		qcom_read_soc_stats(d, &second, &second_votes);
		if (first_votes != second_votes || memcmp(&first, &second, sizeof(first)))
			continue;

		ret = qcom_print_stats(s, &second);
		if (!ret && d->appended_stats_avail)
			seq_printf(s, "Client Votes: %#x\n", second_votes);
		return ret;
	}

	return -EAGAIN;
}

static void qcom_ddr_stats_print(struct seq_file *s, struct ddr_stats_entry *data)
{
	u32 cp_idx;

	/*
	 * DDR statistic have two different types of details encoded.
	 * (1) DDR LPM Stats
	 * (2) DDR Frequency Stats
	 *
	 * The name field have details like which type of DDR stat (bits 8:15)
	 * along with other details as explained below
	 *
	 * In case of DDR LPM stat, name field will be encoded as,
	 * Bits	 -  Meaning
	 * 0:7	 -  DDR LPM name, can be of 0xd4, 0xd3, 0x11 and 0xd0.
	 * 8:15	 -  0x0 (indicates its a LPM stat)
	 * 16:31 -  Unused
	 *
	 * In case of DDR FREQ stats, name field will be encoded as,
	 * Bits  -  Meaning
	 * 0:4   -  DDR Clock plan index (CP IDX)
	 * 5:7   -  Unused
	 * 8:15  -  0x1 (indicates its Freq stat)
	 * 16:31 -  Frequency value in Mhz
	 */
	switch (DDR_STATS_TYPE(data->name)) {
	case 0:
		seq_printf(s, "DDR LPM Stat Name:0x%lx\tcount:%u\tDuration (ticks):%llu\n",
			   DDR_STATS_LPM_NAME(data->name), data->count, data->duration);
		break;
	case 1:
		if (!data->count || !DDR_STATS_FREQ(data->name))
			return;

		cp_idx = DDR_STATS_CP_IDX(data->name);
		seq_printf(s, "DDR Freq %luMhz:\tCP IDX:%u\tcount:%u\tDuration (ticks):%llu\n",
			   DDR_STATS_FREQ(data->name), cp_idx, data->count, data->duration);
		break;
	}
}

static int qcom_ddr_stats_count(struct ddr_stats_data *ddr)
{
	resource_size_t size;
	u32 entry_count;

	if (readl(ddr->base + DDR_STATS_MAGIC_KEY_ADDR) != DDR_STATS_MAGIC_KEY)
		return -ENODATA;

	entry_count = readl(ddr->base + DDR_STATS_NUM_MODES_ADDR);
	if (entry_count > DDR_STATS_MAX_NUM_MODES)
		return -EPROTO;

	size = DDR_STATS_ENTRY_START_ADDR +
	       entry_count * sizeof(struct ddr_stats_entry);
	if (size > ddr->size)
		return -EPROTO;

	return entry_count;
}

/* The mutex serializes Linux requests, not updates by AOSS. Recheck
 * both the record layout and the payload without another QMP request.
 */
static int qcom_ddr_snapshot(struct ddr_stats_data *ddr, int count,
			     size_t offset, void *data, size_t size)
{
	struct ddr_stats_entry check[DDR_STATS_MAX_NUM_MODES];
	int attempt, current_count;

	if (size > sizeof(check) || offset > ddr->size || size > ddr->size - offset)
		return -EPROTO;
	if (!size)
		return 0;

	for (attempt = 0; attempt < 3; attempt++) {
		memcpy_fromio(data, ddr->base + offset, size);
		rmb();
		memcpy_fromio(check, ddr->base + offset, size);
		rmb();
		current_count = qcom_ddr_stats_count(ddr);
		if (current_count < 0)
			return current_count;
		if (current_count != count)
			return -EAGAIN;
		if (!memcmp(data, check, size))
			return 0;
	}

	return -EAGAIN;
}

static int qcom_ddr_stats_show(struct seq_file *s, void *unused)
{
	struct ddr_stats_entry entries[DDR_STATS_MAX_NUM_MODES];
	struct ddr_stats_data *ddr = s->private;
	int count, i, ret;

	mutex_lock(&ddr->lock);
	count = qcom_ddr_stats_count(ddr);
	if (count < 0)
		goto out_unlock;

	/* On recent SoCs AOSS populates durations in message RAM on demand. */
	if (ddr->qmp) {
		ret = qmp_send(ddr->qmp, "{class: ddr, action: freqsync}");
		if (ret) {
			count = ret;
			goto out_unlock;
		}

		count = qcom_ddr_stats_count(ddr);
		if (count < 0)
			goto out_unlock;
	}

	ret = qcom_ddr_snapshot(ddr, count, DDR_STATS_ENTRY_START_ADDR, entries,
				count * sizeof(*entries));
	if (ret)
		count = ret;
out_unlock:
	mutex_unlock(&ddr->lock);
	if (count < 0)
		return count;

	for (i = 0; i < count; i++)
		qcom_ddr_stats_print(s, &entries[i]);

	return 0;
}

static int qcom_ddr_vote_offset(struct ddr_stats_data *ddr, size_t size)
{
	int count = qcom_ddr_stats_count(ddr);
	size_t offset;

	if (count < 0)
		return count;

	offset = DDR_STATS_ENTRY_START_ADDR +
		 count * sizeof(struct ddr_stats_entry);
	if (size > ddr->size - offset)
		return -EPROTO;

	return offset;
}

static int qcom_rpmh_read_votes(struct ddr_stats_data *ddr, const char *request,
			       void *votes, size_t size)
{
	int count, offset, ret;

	/* Both requests write to the same window following the DDR records. */
	mutex_lock(&ddr->lock);
	offset = qcom_ddr_vote_offset(ddr, size);
	if (offset < 0) {
		ret = offset;
		goto out_unlock;
	}

	ret = qmp_send(ddr->qmp, "%s", request);
	if (ret)
		goto out_unlock;

	ret = qcom_ddr_vote_offset(ddr, size);
	if (ret < 0)
		goto out_unlock;
	if (ret != offset) {
		ret = -EAGAIN;
		goto out_unlock;
	}

	count = (offset - DDR_STATS_ENTRY_START_ADDR) / sizeof(struct ddr_stats_entry);
	ret = qcom_ddr_snapshot(ddr, count, offset, votes, size);
out_unlock:
	mutex_unlock(&ddr->lock);
	return ret;
}

static int qcom_ddr_votes_show(struct seq_file *s, void *unused)
{
	__le32 votes[RPMH_V4_NUM_VOTERS];
	int ret, i;
	u32 vote;

	ret = qcom_rpmh_read_votes(s->private, "{class: ddr, res: drvs_ddr_votes}",
				  votes, sizeof(votes));
	if (ret)
		return ret;

	seq_puts(s, "DRV\tAB\tIB\n");
	for (i = 0; i < ARRAY_SIZE(votes); i++) {
		vote = le32_to_cpu(votes[i]);
		if (vote == DDR_VOTE_ABSENT)
			seq_printf(s, "%d\tabsent\tabsent\n", i);
		else if (vote == DDR_VOTE_INVALID)
			seq_printf(s, "%d\tinvalid\tinvalid\n", i);
		else
			seq_printf(s, "%d\t%lu\t%lu\n", i,
				   FIELD_GET(DDR_VOTE_AB_MASK, vote),
				   FIELD_GET(DDR_VOTE_IB_MASK, vote));
	}

	return 0;
}

/*
 * Cliffs ADSP layouts from MiCode 5712080a, adsp_sleepmon.c and
 * sysmon_subsystem_stats.c. These are DSP domain IDs, not Linux PIDs.
 * Look up both items on demand, independently of ADSP sleep accounting.
 */
#define UKE_ADSP_HOST		2
#define UKE_ADSP_DSPPM		624
#define UKE_ADSP_SYSMON		634
#define UKE_ADSP_DOMAINS	5

struct uke_adsp_clients {
	u32 version;
	u32 latency;
	u32 tick;
	struct {
		u32 id;
		u32 active;
	} pd[UKE_ADSP_DOMAINS];
};

static void uke_adsp_print_clients(struct seq_file *s, const struct uke_adsp_clients *clients)
{
	u64 audio = 0, other = 0, unknown = 0;
	int i;

	seq_printf(s, "version=%u tick=%u latency_us=%u\n",
		   clients->version, clients->tick, clients->latency);
	for (i = 0; i < UKE_ADSP_DOMAINS; i++) {
		u32 id = clients->pd[i].id;
		u32 active = clients->pd[i].active;

		if (!id)
			unknown += active;
		else if ((id & 0x7f) == 2)
			audio += active;
		else
			other += active;

		seq_printf(s, "slot=%d domain=%u active=%u\n", i, id, active);
	}
	seq_printf(s, "audio=%llu other=%llu unassigned=%llu\n", audio, other, unknown);
}

static int uke_adsp_clients_show(struct seq_file *s, void *unused)
{
	struct uke_adsp_clients first, second;
	const struct uke_adsp_clients *shared;
	size_t size;
	int attempt;

	shared = qcom_smem_get(UKE_ADSP_HOST, UKE_ADSP_DSPPM, &size);
	if (IS_ERR(shared))
		return PTR_ERR(shared);
	if (!shared || size < sizeof(*shared))
		return -EINVAL;

	for (attempt = 0; attempt < 3; attempt++) {
		memcpy(&first, shared, sizeof(first));
		rmb();
		memcpy(&second, shared, sizeof(second));
		if (!memcmp(&first, &second, sizeof(first)))
			break;
	}
	if (attempt == 3)
		return -EAGAIN;
	if (!second.version && !second.tick)
		return -ENODATA;

	uke_adsp_print_clients(s, &second);
	return 0;
}

struct uke_adsp_event {
	u32 position;
	u32 header;
	u32 data[8];
};

static int uke_adsp_event_read(const u32 *words, size_t bytes, struct uke_adsp_event *event)
{
	size_t word = 0;

	/* A feature's size includes its header. Never cross an item boundary. */
	while (bytes >= sizeof(u32)) {
		u32 header = READ_ONCE(words[word]);
		u32 length = (header >> 16) & 0xfff;

		if (length < sizeof(u32) || length > bytes || length % sizeof(u32))
			return -EINVAL;
		if (header >> 28 == 2) {
			if (length != 7 * sizeof(u32) && length != 9 * sizeof(u32))
				return -EOPNOTSUPP;
			event->position = word;
			event->header = header;
			memcpy(event->data, words + word + 1, length - sizeof(u32));
			return 0;
		}
		word += length / sizeof(u32);
		bytes -= length;
	}
	return bytes ? -EINVAL : -ENODATA;
}

static void uke_adsp_print_votes(struct seq_file *s, const struct uke_adsp_event *event)
{
	const u32 *v = event->data;

	seq_printf(s, "version=%u core_khz=%u ab_bytes=%llu ib_bytes=%llu latency_us=%u",
		   event->header & 0xffff, v[0], (u64)v[2] << 32 | v[1],
		   (u64)v[4] << 32 | v[3], v[5]);
	if (((event->header >> 16) & 0xfff) == 9 * sizeof(u32))
		seq_printf(s, " tick=%llu\n", (u64)v[7] << 32 | v[6]);
	else
		seq_puts(s, " tick=unavailable\n");
}

static int uke_adsp_votes_show(struct seq_file *s, void *unused)
{
	const u32 *words;
	size_t size;
	int attempt, ret;

	words = qcom_smem_get(UKE_ADSP_HOST, UKE_ADSP_SYSMON, &size);
	if (IS_ERR(words))
		return PTR_ERR(words);
	if (!words || size < sizeof(u32))
		return -EINVAL;

	for (attempt = 0; attempt < 3; attempt++) {
		struct uke_adsp_event first = {}, second = {};

		ret = uke_adsp_event_read(words, size, &first);
		if (ret)
			return ret;
		rmb();
		ret = uke_adsp_event_read(words, size, &second);
		if (ret)
			return ret;
		if (memcmp(&first, &second, sizeof(first)))
			continue;

		uke_adsp_print_votes(s, &second);
		return 0;
	}
	return -EAGAIN;
}

/*
 * Bracket both items with the same observation interval. DSPPM and
 * SysMon have independent publishers, so matching copies only show
 * read stability. Never equate the two DSP ticks or use them as Linux time.
 */
static int uke_adsp_window_show(struct seq_file *s, void *unused)
{
	struct uke_adsp_clients a, b;
	const struct uke_adsp_clients *shared;
	size_t bytes, size;
	const u32 *words;
	int attempt, ret;
	u64 start, end;

	shared = qcom_smem_get(UKE_ADSP_HOST, UKE_ADSP_DSPPM, &bytes);
	if (IS_ERR(shared))
		return PTR_ERR(shared);
	if (!shared || bytes < sizeof(*shared))
		return -EINVAL;

	words = qcom_smem_get(UKE_ADSP_HOST, UKE_ADSP_SYSMON, &size);
	if (IS_ERR(words))
		return PTR_ERR(words);
	if (!words || size < sizeof(u32))
		return -EINVAL;

	for (attempt = 0; attempt < 3; attempt++) {
		struct uke_adsp_event first = {}, second = {};

		start = ktime_get_boottime_ns();
		rmb();
		memcpy(&a, shared, sizeof(a));
		rmb();
		ret = uke_adsp_event_read(words, size, &first);
		if (ret)
			return ret;
		rmb();
		ret = uke_adsp_event_read(words, size, &second);
		if (ret)
			return ret;
		rmb();
		memcpy(&b, shared, sizeof(b));
		rmb();
		end = ktime_get_boottime_ns();

		if (end < start || memcmp(&a, &b, sizeof(a)) ||
		    memcmp(&first, &second, sizeof(first)))
			continue;
		if (!b.version && !b.tick)
			return -ENODATA;

		seq_printf(s, "start_ns=%llu end_ns=%llu\n", start, end);
		uke_adsp_print_clients(s, &b);
		uke_adsp_print_votes(s, &second);
		return 0;
	}
	return -EAGAIN;
}

DEFINE_SHOW_ATTRIBUTE(uke_adsp_clients);
DEFINE_SHOW_ATTRIBUTE(uke_adsp_window);
DEFINE_SHOW_ATTRIBUTE(uke_adsp_votes);

/*
 * Read both firmware records around one common counter sample. A matching
 * pair bounds changes during the read, but cannot detect late publication.
 * Keep the in-flight estimate separate from the firmware accumulator.
 */
static int uke_adsp_residency_show(struct seq_file *s, void *unused)
{
	static const u32 items[] = { UKE_ADSP_SLEEP, UKE_ADSP_ISLAND_SLEEP };
	static const char * const names[] = { "adsp", "adsp_island" };
	const struct sleep_stats *shared[2];
	struct sleep_stats a[2], b[2];
	u64 start, end, now, open[2];
	unsigned int attempt, i;
	size_t size;

	for (i = 0; i < ARRAY_SIZE(items); i++) {
		shared[i] = qcom_smem_get(UKE_ADSP_HOST, items[i], &size);
		if (IS_ERR(shared[i]))
			return PTR_ERR(shared[i]);
		if (!shared[i] || size < sizeof(*shared[i]))
			return -EINVAL;
	}

	for (attempt = 0; attempt < 3; attempt++) {
		start = ktime_get_boottime_ns();
		rmb();
		qcom_read_sleep_stats(shared[0], &a[0]);
		qcom_read_sleep_stats(shared[1], &a[1]);
		rmb();
		now = arch_timer_read_counter();
		rmb();
		qcom_read_sleep_stats(shared[1], &b[1]);
		qcom_read_sleep_stats(shared[0], &b[0]);
		rmb();
		end = ktime_get_boottime_ns();
		if (end < start || memcmp(a, b, sizeof(a)))
			continue;

		for (i = 0; i < ARRAY_SIZE(items); i++) {
			if (b[i].last_entered_at > now || b[i].last_exited_at > now)
				break;
			open[i] = b[i].last_entered_at > b[i].last_exited_at ?
				  now - b[i].last_entered_at : 0;
		}
		if (i != ARRAY_SIZE(items))
			continue;

		seq_printf(s, "schema=1 start_ns=%llu end_ns=%llu counter=%llu\n",
			   start, end, now);
		for (i = 0; i < ARRAY_SIZE(items); i++)
			seq_printf(s, "%s count=%u entered=%llu exited=%llu accumulated=%llu open=%llu\n",
				   names[i], b[i].count, b[i].last_entered_at,
				   b[i].last_exited_at, b[i].accumulated, open[i]);
		return 0;
	}

	return -EAGAIN;
}
DEFINE_SHOW_ATTRIBUTE(uke_adsp_residency);
DEFINE_SHOW_ATTRIBUTE(qcom_soc_sleep_stats);
DEFINE_SHOW_ATTRIBUTE(qcom_subsystem_sleep_stats);
DEFINE_SHOW_ATTRIBUTE(qcom_ddr_stats);
DEFINE_SHOW_ATTRIBUTE(qcom_ddr_votes);

static void qcom_create_ddr_stat_files(struct qcom_stats_data *data,
				       void __iomem *reg, resource_size_t size,
				       const struct stats_config *config)
{
	struct ddr_stats_data *ddr = &data->ddr;

	if (!config->ddr_stats_offset || size <= config->ddr_stats_offset)
		return;

	ddr->size = size - config->ddr_stats_offset;
	if (ddr->size < DDR_STATS_ENTRY_START_ADDR)
		return;

	ddr->base = reg + config->ddr_stats_offset;
	if (readl(ddr->base + DDR_STATS_MAGIC_KEY_ADDR) != DDR_STATS_MAGIC_KEY)
		return;

	mutex_init(&ddr->lock);
	debugfs_create_file("ddr_stats", 0400, data->root, ddr, &qcom_ddr_stats_fops);
	if (config->ddr_votes && ddr->qmp)
		debugfs_create_file("drvs_ddr_votes", 0400, data->root, ddr, &qcom_ddr_votes_fops);
}

static void qcom_create_soc_sleep_stat_files(struct dentry *root, void __iomem *reg,
					     struct stats_data *d,
					     const struct stats_config *config)
{
	char stat_type[sizeof(u32) + 1] = {0};
	size_t stats_offset = config->stats_offset;
	u32 offset = 0, type;
	int i, j;

	/*
	 * On RPM targets, stats offset location is dynamic and changes from target
	 * to target and sometimes from build to build for same target.
	 *
	 * In such cases the dynamic address is present at 0x14 offset from base
	 * address in devicetree. The last 16bits indicates the stats_offset.
	 */
	if (config->dynamic_offset) {
		stats_offset = readl(reg + RPM_DYNAMIC_ADDR);
		stats_offset &= RPM_DYNAMIC_ADDR_MASK;
	}

	for (i = 0; i < config->num_records; i++) {
		d[i].base = reg + offset + stats_offset;

		/*
		 * Read the low power mode name and create debugfs file for it.
		 * The names read could be of below,
		 * (may change depending on low power mode supported).
		 * For rpmh-sleep-stats: "aosd", "cxsd" and "ddr".
		 * For rpm-sleep-stats: "vmin" and "vlow".
		 */
		type = readl(d[i].base);
		for (j = 0; j < sizeof(u32); j++) {
			stat_type[j] = type & 0xff;
			type = type >> 8;
		}
		strim(stat_type);
		debugfs_create_file(stat_type, 0400, root, &d[i],
				    &qcom_soc_sleep_stats_fops);

		offset += sizeof(struct sleep_stats);
		if (d[i].appended_stats_avail)
			offset += sizeof(struct appended_stats);
	}
}

static void qcom_create_subsystem_stat_files(struct dentry *root,
					     const struct stats_config *config,
					     struct device_node *node)
{
	int i;

	if (!config->subsystem_stats_in_smem)
		return;

	for (i = 0; i < ARRAY_SIZE(subsystems); i++) {
		if (config->subsystem_stats_from_dt &&
		    of_property_match_string(node, "ss-name", subsystems[i].name) < 0)
			continue;

		debugfs_create_file(subsystems[i].name, 0400, root, (void *)&subsystems[i],
				    &qcom_subsystem_sleep_stats_fops);
	}
}

static void qcom_stats_put_qmp(void *qmp)
{
	qmp_put(qmp);
}

static int qcom_stats_probe(struct platform_device *pdev)
{
	void __iomem *reg;
	const struct stats_config *config;
	struct qcom_stats_data *data;
	struct resource *res;
	struct qmp *qmp;
	struct stats_data *d;
	int i, ret;

	config = device_get_match_data(&pdev->dev);
	if (!config)
		return -ENODEV;

	reg = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(reg))
		return PTR_ERR(reg);

	data = devm_kzalloc(&pdev->dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	d = devm_kzalloc_objs(&pdev->dev, *d, config->num_records);
	if (!d)
		return -ENOMEM;

	for (i = 0; i < config->num_records; i++)
		d[i].appended_stats_avail = config->appended_stats_avail;
	/*
	 * QMP is used for DDR stats syncing to MSG RAM for recent SoCs (SM8450 onwards).
	 * The prior SoCs do not need QMP handle as the required stats are already present
	 * in MSG RAM, provided the DDR_STATS_MAGIC_KEY matches.
	 */
	if (of_property_present(pdev->dev.of_node, "qcom,qmp")) {
		qmp = qmp_get(&pdev->dev);
		if (IS_ERR(qmp))
			return PTR_ERR(qmp);

		ret = devm_add_action_or_reset(&pdev->dev, qcom_stats_put_qmp, qmp);
		if (ret)
			return ret;
		data->ddr.qmp = qmp;
	}

	data->root = debugfs_create_dir("qcom_stats", NULL);

	qcom_create_subsystem_stat_files(data->root, config, pdev->dev.of_node);
	if (config->subsystem_stats_from_dt &&
	    of_machine_is_compatible("xiaomi,uke") &&
	    of_machine_is_compatible("qcom,sm7675") &&
	    of_property_match_string(pdev->dev.of_node, "ss-name", "adsp") >= 0) {
		debugfs_create_file("adsp_clients", 0400, data->root, NULL,
				    &uke_adsp_clients_fops);
		debugfs_create_file("adsp_votes", 0400, data->root, NULL,
				    &uke_adsp_votes_fops);
		debugfs_create_file("adsp_window", 0400, data->root, NULL,
				    &uke_adsp_window_fops);
		if (config->subsystem_stats_in_smem &&
		    of_property_match_string(pdev->dev.of_node, "ss-name", "adsp_island") >= 0)
			debugfs_create_file("adsp_residency", 0400, data->root, NULL,
					    &uke_adsp_residency_fops);
	}
	qcom_create_soc_sleep_stat_files(data->root, reg, d, config);
	qcom_create_ddr_stat_files(data, reg, resource_size(res), config);

	platform_set_drvdata(pdev, data);

	device_set_pm_not_required(&pdev->dev);

	return 0;
}

static void qcom_stats_remove(struct platform_device *pdev)
{
	struct qcom_stats_data *data = platform_get_drvdata(pdev);

	debugfs_remove_recursive(data->root);
}

static const struct stats_config rpm_data = {
	.stats_offset = 0,
	.num_records = 2,
	.appended_stats_avail = true,
	.dynamic_offset = true,
	.subsystem_stats_in_smem = false,
};

/* Older RPM firmwares have the stats at a fixed offset instead */
static const struct stats_config rpm_data_dba0 = {
	.stats_offset = 0xdba0,
	.num_records = 2,
	.appended_stats_avail = true,
	.dynamic_offset = false,
	.subsystem_stats_in_smem = false,
};

static const struct stats_config rpm_data_shikra = {
	.stats_offset = 0,
	.num_records = 2,
	.appended_stats_avail = true,
	.dynamic_offset = true,
	.subsystem_stats_in_smem = true,
};

static const struct stats_config rpmh_data_sdm845 = {
	.stats_offset = 0x48,
	.num_records = 2,
	.appended_stats_avail = false,
	.dynamic_offset = false,
	.subsystem_stats_in_smem = true,
};

static const struct stats_config rpmh_data = {
	.stats_offset = 0x48,
	.ddr_stats_offset = 0xb8,
	.num_records = 3,
	.appended_stats_avail = false,
	.dynamic_offset = false,
	.subsystem_stats_in_smem = true,
};

static const struct stats_config rpmh_v4_data = {
	.stats_offset = 0x48,
	.ddr_stats_offset = 0xb8,
	.num_records = 3,
	.subsystem_stats_in_smem = true,
	.subsystem_stats_from_dt = true,
	.ddr_votes = true,
};

static const struct of_device_id qcom_stats_table[] = {
	{ .compatible = "qcom,apq8084-rpm-stats", .data = &rpm_data_dba0 },
	{ .compatible = "qcom,msm8226-rpm-stats", .data = &rpm_data_dba0 },
	{ .compatible = "qcom,msm8916-rpm-stats", .data = &rpm_data_dba0 },
	{ .compatible = "qcom,msm8974-rpm-stats", .data = &rpm_data_dba0 },
	{ .compatible = "qcom,rpm-stats", .data = &rpm_data },
	{ .compatible = "qcom,rpmh-stats", .data = &rpmh_data },
	{ .compatible = "qcom,rpmh-stats-v4", .data = &rpmh_v4_data },
	{ .compatible = "qcom,sdm845-rpmh-stats", .data = &rpmh_data_sdm845 },
	{ .compatible = "qcom,shikra-rpm-stats", .data = &rpm_data_shikra },
	{ }
};
MODULE_DEVICE_TABLE(of, qcom_stats_table);

static struct platform_driver qcom_stats = {
	.probe = qcom_stats_probe,
	.remove = qcom_stats_remove,
	.driver = {
		.name = "qcom_stats",
		.of_match_table = qcom_stats_table,
	},
};

static int __init qcom_stats_init(void)
{
	return platform_driver_register(&qcom_stats);
}
late_initcall(qcom_stats_init);

static void __exit qcom_stats_exit(void)
{
	platform_driver_unregister(&qcom_stats);
}
module_exit(qcom_stats_exit)

MODULE_DESCRIPTION("Qualcomm Technologies, Inc. (QTI) Stats driver");
MODULE_LICENSE("GPL v2");
