// SPDX-License-Identifier: GPL-2.0-only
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
}
