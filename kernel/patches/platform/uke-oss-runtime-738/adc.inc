// SPDX-License-Identifier: GPL-2.0-only
static void reset(void)
{
	fault = reads = clears = configures = polls = status_reads = 0;
	clear_fails = status_fails = poll_fails = 0;
	sticky = false;
}

/* A lost bus reply can mean that the clear either happened or did not. */
static void recover(u8 other, int scenario)
{
	const int errors[] = { 0, 0, -ENXIO, -EIO, -EBUSY, -ENXIO, -EBUSY, -EBUSY };
	struct adc5_chip adc = { 0 };
	struct adc5_channel_common_prop prop = { 0 };
	u16 data = 0xbeef;

	reset();
	status = other;
	clear_fails = 1;
	code = 19;
	assert(adc5_gen3_do_conversion(&adc, &prop, &data) == -EIO);
	assert(data == 0xbeef && adc.eoc_pending && status == (other | 1));

	reset();
	code = 20;
	switch (scenario) {
	case 1: status = other; break;
	case 2: status_fails = 1; break;
	case 3: clear_fails = 1; break;
	case 4: poll_fails = 2; break;
	case 5: status_fails = 2; break;
	case 6: sticky = true; break;
	case 7: poll_fails = 1; break;
	}
	assert(adc5_gen3_do_conversion(&adc, &prop, &data) == errors[scenario]);
	if (errors[scenario]) {
		assert(adc.eoc_pending && !configures && !reads && data == 0xbeef);
		reset();
		assert(!adc5_gen3_do_conversion(&adc, &prop, &data));
	} else if (scenario == 1) {
		assert(clears == 1 && status_reads == 1 && polls == 1);
	} else {
		assert(clears == 2 && status_reads == 2 && polls == 2);
	}
	assert(!adc.eoc_pending && configures == 1 && reads == 1);
	assert(data == 20 && status == other);
}

int main(void)
{
	const int errors[] = { 0, -EBUSY, -EACCES, -ETIMEDOUT, -EREMOTEIO, -EIO, -EREMOTEIO };
	struct adc5_channel_common_prop prop = { 0 };

	for (unsigned error = 0; error < 7; error++)
	for (code = 0; code <= UINT16_MAX; code++) {
		struct adc5_chip adc = { 0 };
		u16 data = 1234;
		int expected = errors[error];

		reset();
		fault = error;
		status = 0xfe;
		if (!fault && code == ADC5_USR_DATA_CHECK)
			expected = -EINVAL;
		assert(adc5_gen3_do_conversion(&adc, &prop, &data) == expected);
		assert(reads == (fault == 0 || fault >= 4));
		if (clears != reads)
			fprintf(stderr, "fault=%u reads=%u clears=%u status=%02x\n",
				fault, reads, clears, status);
		assert(clears == reads);
		assert(!status_reads && polls == 1);
		assert(adc.eoc_pending == (fault == 5 || fault == 6));
		assert(status == (0xfe | adc.eoc_pending));
		assert(data == (expected ? 1234U : code));
	}
	for (unsigned other = 0; other < 256; other += 2)
		for (int scenario = 0; scenario < 8; scenario++)
			recover(other, scenario);
	puts("ADC5 Gen3: 458752 conversions and 1024 acknowledgment recovery cases passed");
}
