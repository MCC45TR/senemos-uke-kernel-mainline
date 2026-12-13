// SPDX-License-Identifier: GPL-2.0-only
int main(void)
{
	unsigned cases = 0;
	for (int wc = 0; wc <= 1; wc++)
	for (int err = 0; err <= 2 + wc; err++)
	for (size_t n = 1; n <= 112; n++) {
		failure = err;
		gets = dirty_puts = moves = sg_free = 0;
		bo.base.dev = &drm;
		bo.base.size = n * 1024 * 1024;
		bo.flags = wc ? MSM_BO_WC : 0;
		if (err) {
			for (int i = 1; i <= 2; i++) {
				assert(PTR_ERR(get_pages(&bo.base)) == (err == 3 ? -EIO : -ENOMEM));
				assert(!bo.pages && !bo.sgt && !refs && !maps && !tables);
				assert(!dirty_puts && !moves && !balance && gets == i);
				assert(sg_free == (err == 3 ? i : 0));
			}
		}
		failure = 0;
		assert(get_pages(&bo.base) == pages && bo.sgt);
		assert(get_pages(&bo.base) == pages && gets == (err ? 3 : 1));
		assert(balance == (ssize_t)bo.base.size && moves == 1);
		assert(refs == 1 && maps == wc && tables == 1);
		put_pages(&bo.base);
		put_pages(&bo.base);
		assert(!bo.pages && !bo.sgt && !refs && !maps && !tables);
		assert(dirty_puts == 1 && moves == 2 && !balance);
		cases++;
	}
	printf("GEM page lifecycle: %u cases passed\n", cases);
}
