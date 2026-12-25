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

static void screen_limits(void)
{
	const struct ssc_description *d = &ssc_descriptions[22];
	s64 out[16] = {};
	u8 data[68] = {10, 64, 0, 0, 128, 63, 0, 0, 128, 63, 0, 0, 128, 191};
	struct uke_ssc_event e = {1025, 1, {data, sizeof(data)}};
	unsigned int i;

	data[66] = 16;
	data[67] = 3;
	assert(!ssc_algorithm_event(d, &e, out));
	assert(out[0] == 0x3f800000 && out[1] == 0x3f800000 && out[2] == 0xbf800000U);
	data[64] = 0x80;
	data[65] = 0x7f;
	assert(ssc_algorithm_event(d, &e, out) == -EBADMSG);
	memset(data + 2, 0, 66);
	for (i = 1; i <= 16; i++) {
		data[1] = i * 4;
		data[2 + i * 4] = 16;
		data[3 + i * 4] = 3;
		e.payload.size = i * 4 + 4;
		assert((ssc_algorithm_event(d, &e, out) == 0) == (i == 2 || i == 16));
		if (i == 2)
			assert(out[2] == -1 && !out[15]);
		data[2 + i * 4] = data[3 + i * 4] = 0;
	}
}

static void vector(unsigned int index, unsigned int id, unsigned int count)
{
	const struct ssc_description *desc = &ssc_descriptions[index];
	s64 out[16] = {};
	u8 data[68] = { 10, count * 4 };
	struct uke_ssc_event e = {id, 1, {data, 4 * count + 4}};
	unsigned int i;

	assert(desc->dimensions == count || (index == 26 && count == 10) ||
	       (index == 22 && count == 16));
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
static void metadata_limits(void)
{
	struct uke_ssc_attributes a = {.available = true, .stream_type = 1, .name = "ccd_amd"};
	struct uke_ssc_suid x = {1, 2}, y = {2, 1};
	struct uke_ssc_suids pair = {.count = 2, .suid = {x, y}};
	const char *api = "sns_std_sensor.proto";
	u8 raw[] =
		"\x0a\x14\x08\x00\x12\x10\x0a\x0e\x12\x0cscreen_down\0"
		"\x0a\x14\x08\x02\x12\x10\x0a\x0e\x12\x0cscreen_down\0"
		"\x0a\x08\x08\x03\x12\x04\x0a\x02\x28\x01"
		"\x0a\x0f\x08\x10\x12\x0b\x0a\x09\x21\x01\0\0\0\0\0\0\0"
		"\x0a\x1f\x08\x05\x12\x1b\x0a\x17\x12\x15sns_std_sensor.proto\0\x0a\0"
		"\x0a\0";
	struct uke_ssc_view wire = {raw, sizeof(raw) - 3};

	assert(ssc_same_pair(x, y, &pair));
	assert(ssc_same_pair(y, x, &pair));
	pair.count = 1;
	assert(!ssc_same_pair(x, y, &pair));
	pair.count = 2;
	pair.suid[0].high++;
	assert(!ssc_same_pair(x, y, &pair));
	assert(!ssc_attributes_usable(&ssc_descriptions[24], &a));
	assert(!uke_ssc_decode_attributes(wire, "screen_down", api, &a));
	assert(ssc_attributes_usable(&ssc_descriptions[22], &a));
	assert(uke_ssc_decode_attributes(wire, "eqm", api, &a) == -EBADMSG);
	assert(uke_ssc_decode_attributes(wire, "screen_down", "other", &a) == -ENOMSG);
	wire.size--;
	assert(uke_ssc_decode_attributes(wire, "screen_down", api, &a) == -EBADMSG);
	wire.size++;
	raw[wire.size - 4] ^= 1;
	assert(uke_ssc_decode_attributes(wire, "screen_down", api, &a) == -EBADMSG);
	raw[wire.size - 4] ^= 1;
	raw[wire.size - 32] += 2;
	raw[wire.size - 28] += 2;
	wire.size += 2;
	assert(uke_ssc_decode_attributes(wire, "screen_down", api, &a) == -EBADMSG);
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
	metadata_limits();
	for (i = 22; i < 26; ++i) {
		strcpy(a.name, ssc_descriptions[i].datatype);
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
	vector(22, 1025, 16);
	screen_limits();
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
