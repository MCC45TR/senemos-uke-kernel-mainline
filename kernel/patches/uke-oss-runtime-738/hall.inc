// SPDX-License-Identifier: GPL-2.0-only
int main(void)
{
	int initial, final, pin, code, count = 0;

	assert(original_gpio_main() == 0);
	for (initial = 0; initial < 2; initial++)
	for (final = 0; final < 2; final++)
	for (code = 0; code < 2; code++) {
		struct input_dev input = { 0 };
		struct device dev = { .wake = !code };
		struct smp2p_switch sw = {
			.dev = &dev, .input = &input, .open_irq = 10,
			.closed_irq = 11, .code = code
		};

		reset();
		switch_mid_read = true;
		open_level = !initial;
		closed_level = initial;
		target_closed = final;
		smp2p_switch_irq(final ? 11 : 10, &sw);
		assert(!switch_mid_read && input.reports == 1 && input.state == final);
		assert(wakes == (!final && !code) && !gpio_gets);
		count++;
	}
	if (CONFIG_GPIOLIB)
	for (final = 0; final < 2; final++)
	for (pin = 0; pin < 2; pin++)
	for (initial = 0; initial < 2; initial++) {
		struct input_dev input = { 0 };
		struct device dev = { .wake = true };
		struct smp2p_switch sw = {
			.dev = &dev, .input = &input, .open_irq = 10, .closed_irq = 11
		};

		reset();
		dev.data = &sw;
		gpio_property = true;
		gpio_samples[0] = pin;
		gpio_samples[1] = initial;
		target_closed = final;
		publish_during_sample = true;
		smp2p_switch_start(&sw);
		assert(!publish_during_sample && !gpio_held && gpio_puts == 1);
		assert(!sw.initial_work.pending && input.reports == 1 && !wakes);
		assert(input.syncs == 1 && input.state == final);
		count++;
	}
	printf("Paired Hall levels: %d transition and startup races passed\n", count);
}
