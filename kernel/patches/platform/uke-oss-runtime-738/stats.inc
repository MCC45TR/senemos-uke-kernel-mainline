// SPDX-License-Identifier: GPL-2.0-only
static void check_mmio(void)
{
	struct stats_data d = { .base = &mmio };
	struct seq_file seq = { .private = &d };
	unsigned int cases = 0;
	char expected[256];

	counter = 150;
	for (int appended = 0; appended <= 1; appended++) {
		d.appended_stats_avail = with_votes = appended;
		for (field = 1; field <= 5 + appended; field++) {
			for (busy = 0; busy <= 3; busy++) {
				int pairs = busy == 3 ? 3 : busy + 1;
				struct sleep_stats *st = &mmio.stat;

				*st = (struct sleep_stats){ 1, 12, 120, 50, 40 };
				mmio.appended.client_votes = 0xabc;
				barriers = reads = vote_reads = 0;
				seq.buf[0] = 0;
				assert(qcom_soc_sleep_stats_show(&seq, NULL) == (busy == 3 ? -EAGAIN : 0));
				assert(reads == 2 * pairs && barriers == pairs);
				assert(vote_reads == appended * reads);
				cases++;
				if (busy == 3) {
					assert(!seq.buf[0]);
					continue;
				}
				snprintf(expected, sizeof(expected),
					 "Count: %u\nLast Entered At: %llu\nLast Exited At: %llu\n"
					 "Accumulated Duration: %llu\n",
					 st->count, st->last_entered_at, st->last_exited_at,
					 st->accumulated + (counter - st->last_entered_at));
				if (appended)
					snprintf(expected + strlen(expected), sizeof(expected) - strlen(expected),
						 "Client Votes: %#x\n", mmio.appended.client_votes);
				assert(!strcmp(seq.buf, expected));
			}
		}
	}
	busy = 0;
	seq.buf[0] = 0;
	mmio.stat.last_exited_at = counter + 1;
	assert(qcom_soc_sleep_stats_show(&seq, NULL) == -EAGAIN && !seq.buf[0]);
	mmio.stat.last_exited_at = counter;
	assert(!qcom_soc_sleep_stats_show(&seq, NULL));
	assert(strstr(seq.buf, "Accumulated Duration: 40\n"));
	mmio.stat.last_exited_at = 50;
	mmio.stat.accumulated = UINT64_MAX;
	seq.buf[0] = 0;
	assert(qcom_soc_sleep_stats_show(&seq, NULL) == -EOVERFLOW && !seq.buf[0]);
	printf("RPM/RPMh: %u MMIO snapshots, clock boundaries and overflow passed\n", cases);
}

int main(void)
{
	struct subsystem_data sub = { 0 };
	struct seq_file seq = { .private = &sub };
	for (length = 0; length < sizeof(shared); length++) {
		assert(qcom_subsystem_sleep_stats_show(&seq, NULL) == (length ? -EINVAL : 0));
		assert(!seq.buf[0]);
	}
	for (busy = 0; busy <= 3; busy++) {
		barriers = 0;
		counter = 150;
		seq.buf[0] = 0;
		shared = (struct sleep_stats){ 1, 12, 120, 50, 40 };
		assert(qcom_subsystem_sleep_stats_show(&seq, NULL) == (busy == 3 ? -EAGAIN : 0));
		assert(barriers == (busy == 3 ? 3 : busy + 1));
		if (busy < 3) {
			unsigned int count;
			assert(sscanf(seq.buf, "Count: %u", &count) == 1 && count == shared.count);
			assert(strstr(seq.buf, "Accumulated Duration: 70\n"));
		} else {
			assert(!seq.buf[0]);
		}
	}
	counter = 119;
	assert(qcom_print_stats(&seq, &shared) == -EAGAIN && !seq.buf[0]);
	counter = 150;
	shared.accumulated = UINT64_MAX - 29;
	assert(qcom_print_stats(&seq, &shared) == -EOVERFLOW && !seq.buf[0]);
	shared.accumulated = 40;
	shared.last_exited_at = 140;
	assert(!qcom_print_stats(&seq, &shared));
	assert(strstr(seq.buf, "Accumulated Duration: 40\n"));
	puts("RPMh: absent, short, in-flight, asleep, awake and overflow cases passed");
	check_mmio();
}
