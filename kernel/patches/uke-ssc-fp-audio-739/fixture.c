// SPDX-License-Identifier: GPL-2.0-only
static void matrix_limits(void)
{
	const struct ssc_description *d = &ssc_descriptions[26];
	s64 out[16] = {};
	u8 data[68] = {10};
	struct uke_ssc_event e = {1024, 1, {data, 0}};
	unsigned int i;

	for (i = 1; i <= 16; i++) {
		data[1] = 4 * i;
		data[2 + 4 * i] = 16;
		data[3 + 4 * i] = 3;
		e.payload.size = 4 + 4 * i;
		assert((ssc_algorithm_event(d, &e, out) == 0) == (i == 9 || i == 10));
		if (i == 10) {
			assert(!out[9]);
			data[40] = 0x80;
			data[41] = 0x7f;
			assert(ssc_algorithm_event(d, &e, out) == -EBADMSG);
			data[40] = data[41] = 0;
		}
		data[2 + 4 * i] = data[3 + 4 * i] = 0;
	}
}

static void vector(unsigned int index, unsigned int id, unsigned int count)
{
	const struct ssc_description *desc = &ssc_descriptions[index];
	s64 out[16] = {};
	u8 data[68] = { 10, count * 4 };
	struct uke_ssc_event e = {id, 1, {data, 4 * count + 4}};
	unsigned int i;

	assert(desc->dimensions == count || (index == 26 && count == 10));
	for (i = 0; i < count; i++) {
		data[2 + 4 * i] = i;
		data[5 + 4 * i] = 0x40;
	}
	data[2 + 4 * count] = 16;
	data[3 + 4 * count] = 3;
	assert(!ssc_algorithm_event(desc, &e, out));
	if (index == 26 && count == 9)
		assert(out[9] == -1);
	for (i = 0; i < count; i++)
		assert(out[i] == 0x40000000U + i);
	e.message++;
	assert(ssc_algorithm_event(desc, &e, out) == -ENOMSG);
	e.message--;
	data[3 + 4 * count] = 0;
	assert(ssc_algorithm_event(desc, &e, out) == -EAGAIN);
	data[3 + 4 * count] = 1;
	data[4] = 0x80;
	data[5] = 0x7f;
	assert(ssc_algorithm_event(desc, &e, out) == -EBADMSG);
	data[5] = 0x40;
	for (i = 0; i < 4 * count + 4; i++) {
		e.payload.size = i;
		assert(ssc_algorithm_event(desc, &e, out) < 0);
	}
}
int main(void)
{
	struct uke_ssc_attributes a = {.available = true, .stream_type = 1};
	struct uke_fp fp = {64, 4200, {300000,466500,600000,806000,933000,1066000}};
	u8 mode[] = {10, 4, 8, 2, 16, 1, 10, 4, 8, 3, 16, 2};
	u8 amd[] = {8, 1};
	struct uke_ssc_event e = {772, 1, {mode, sizeof(mode)}};
	s64 out[16];
	u32 vote;
	int i;

	assert(SSC_SENSOR_COUNT == 28);
	matrix_limits();
	for (i = 22; i < 26; ++i) {
		assert(ssc_attributes_usable(&ssc_descriptions[i], &a));
		a.hlos_incompatible = true;
		assert(!ssc_attributes_usable(&ssc_descriptions[i], &a));
		a.hlos_incompatible = false;
	}
	assert(!ssc_attributes_usable(&ssc_descriptions[26], &a));
	assert(!ssc_attributes_usable(&ssc_descriptions[27], &a));
	a.stream_type = 0;
	a.rate[0] = 0x41200000U;
	a.rate_count = 1;
	assert(ssc_attributes_usable(&ssc_descriptions[26], &a));
	vector(22, 1025, 2);
	vector(23, 1058, 16);
	vector(26, 1024, 9);
	vector(26, 1024, 10);
	assert(!ssc_algorithm_event(&ssc_descriptions[25], &e, out));
	assert(out[0] == 0xffffffffU && out[2] == 1 && out[3] == 2);
	mode[9] = 2;
	assert(ssc_algorithm_event(&ssc_descriptions[25], &e, out) == -EBADMSG);
	mode[9] = 9;
	assert(ssc_algorithm_event(&ssc_descriptions[25], &e, out) == -EBADMSG);
	e.payload = (struct uke_ssc_view){amd, 2};
	assert(!ssc_algorithm_event(&ssc_descriptions[24], &e, out) && out[0] == 1);
	amd[1] = 3;
	assert(ssc_algorithm_event(&ssc_descriptions[24], &e, out) == -EBADMSG);
	assert(!uke_fp_encode(&fp, 0, &vote) && vote == 0);
	for (i = 0; i < 6; i++)
		assert(!uke_fp_encode(&fp, fp.table[i], &vote) && vote == fp.table[i] * 64 / 4200);
	assert(uke_fp_encode(&fp, 1, &vote) == -ERANGE);
	fp.unit = 1;
	assert(uke_fp_encode(&fp, 1066000, &vote) == -ERANGE);
	fp.unit = 0;
	assert(uke_fp_encode(&fp, 1066000, &vote) == -EINVAL);
	puts("PASS SSC algorithm vectors, metadata and malformed reports, LLCC command bounds");
}
