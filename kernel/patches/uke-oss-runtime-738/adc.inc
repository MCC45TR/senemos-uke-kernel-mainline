// SPDX-License-Identifier: GPL-2.0-only
int main(void)
{
	const int errors[] = { 0, -EBUSY, -EACCES, -ETIMEDOUT, -EIO, -EIO };
	struct adc5_chip adc = { 0 };
	struct adc5_channel_common_prop prop = { 0 };
	for (fault = 0; fault < 6; fault++)
	for (code = 0; code <= UINT16_MAX; code++) {
		int expected = errors[fault];
		u16 data = 1234;

		reads = clears = 0;
		if (!fault && code == ADC5_USR_DATA_CHECK)
			expected = -EINVAL;
		assert(adc5_gen3_do_conversion(&adc, &prop, &data) == expected);
		assert(reads == (fault == 0 || fault >= 4));
		assert(clears == (fault == 0 || fault == 5));
		assert(data == (expected ? 1234U : code));
	}
	puts("ADC5 Gen3: 393216 conversion and refusal cases passed");
}
