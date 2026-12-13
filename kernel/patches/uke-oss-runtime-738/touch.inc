// SPDX-License-Identifier: GPL-2.0-only
	for (unsigned int state = 0; state < 4; state++)
	for (unsigned int delay = 0; delay <= 200; delay++) {
		reset(&t);
		t.candidate_valid = state & 1;
		t.contacts_active = state & 2;
		t.frame_counter = 7;
		t.frame_counter_valid = true;
		t.last_progress = ~0UL - 50;
		jiffies = t.last_progress + delay;
		nvt_read_contacts(&t);
		assert(released == (delay >= 100 && (state & 2)));
		assert(t.candidate_valid == (delay < 100 && (state & 1)));
		assert(!queued && !published && t.booted && t.frame_counter_valid);
		nvt_read_contacts(&t);
		assert(!published && released == (delay >= 100 && (state & 2)));
	}
	puts("NT36532: 804 frozen contact and wraparound cases passed");
