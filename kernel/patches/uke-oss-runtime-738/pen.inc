// SPDX-License-Identifier: GPL-2.0-only
int main(void)
{
	struct hid_usage usage = { HID_UP_MSVENDOR + 1 };
	struct hid_field field = { 1, 0, 0, 8, 2, &usage };
	struct hid_report r = { HID_INPUT_REPORT, 5, 16, 1, { &field } };
	struct hid_device h = { .bus = 5, .vendor = 0x22, .product = 0x4d80 };
	u8 data[] = { 5, 0, 0, 0 };

	h.report_enum[0].report_id_hash[5] = &r;
	for (fail = 1; fail < 5; fail++) {
		assert(xiaomi_probe(&h, NULL) < 0);
		assert(!started && !registered && !h.data);
	}
	fail = 0;
	for (int i = 0; i < 10; i++) {
		struct hid_device other = h;
		struct hid_report bad = r;
		struct hid_field f = field;
		struct hid_usage u = usage;

		other.report_enum[0].report_id_hash[5] = &bad;
		bad.field[0] = &f;
		f.usage = &u;
		switch (i) {
		case 0: other.bus = 3; break;
		case 1: other.product = 0x5081; break;
		case 2: other.vendor = 0x2717; break;
		case 3: u.hid = 0x000d0030; break;
		case 4: bad.size = 12; break;
		case 5: bad.maxfield = 0; break;
		case 6: f.report_offset = 4; break;
		case 7: f.report_count = 1; break;
		case 8: f.flags = HID_MAIN_ITEM_CONSTANT; break;
		case 9: f.flags = HID_MAIN_ITEM_RELATIVE; break;
		}
		assert(!xiaomi_probe(&other, NULL) && !registered && started);
		xiaomi_remove(&other);
	}
	fail = 6;
	assert(xiaomi_probe(&h, NULL) == -ENOMEM && !h.data && !started);
	fail = 0;
	assert(!xiaomi_probe(&h, NULL) && h.data && registered);
	data[1] = 42;
	assert(!xiaomi_focus_event(&h, &r, data, 3) && !raw && !last);
	fail = 5;
	assert(h.data->open(h.data) < 0 && !opened);
	fail = 0;
	assert(!h.data->open(h.data) && opened == 1);
	for (int n = 0; n <= UINT16_MAX; n++) {
		data[1] = n;
		data[2] = n >> 8;
		assert(!xiaomi_focus_event(&h, &r, data, 3));
		assert(last == (n > 8191 ? 0 : n));
	}
	assert(raw == 8192 && syncs == 65536);
	for (int size = -1; size <= 4; size++)
		if (size != 3)
			assert(xiaomi_focus_sample(&r, data, size) == -EINVAL);
	data[1] = 17;
	data[2] = 0;
	assert(!xiaomi_focus_event(&h, &r, data, 3) && last == 17);
	assert(!xiaomi_focus_event(&h, &r, data, 3) && raw == 8194);
	assert(!xiaomi_suspend(&h, 0) && !last);
	assert(!xiaomi_focus_event(&h, &r, data, 3) && !last && raw == 8194);
	assert(!xiaomi_resume(&h) && !last);
	field.report_size = 16;
	field.report_count = 1;
	assert(!xiaomi_focus_event(&h, &r, data, 3) && last == 17);
	data[0] = 6;
	assert(!xiaomi_focus_event(&h, &r, data, 3) && !last);
	h.data->close(h.data);
	assert(!opened && !last);
	data[0] = 5;
	assert(!xiaomi_focus_event(&h, &r, data, 3) && !last && raw == 8195);
	assert(!xiaomi_suspend(&h, 0));
	assert(!h.data->open(h.data));
	assert(!xiaomi_focus_event(&h, &r, data, 3) && !last);
	assert(!xiaomi_resume(&h) && !last);
	assert(!xiaomi_focus_event(&h, &r, data, 3) && last == 17);
	xiaomi_remove(&h);
	assert(!started && !registered && !h.data && !opened);
	puts("Focus Pen: 65536 samples, descriptor, transport, open, suspend and teardown passed");
}
