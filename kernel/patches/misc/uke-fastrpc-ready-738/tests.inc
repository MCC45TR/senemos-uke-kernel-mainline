// SPDX-License-Identifier: GPL-2.0-only
static void exercise(void)
{
	u64 original = 0x7fffffff;
	struct rpmsg_device rp = {.dev = {.dma_mask = &original, .coherent_dma_mask = 42}};
	int errors[] = {0, -ENOMEM, -EIO, -EAGAIN, -EEXIST, -EEXIST, -EPERM};
	struct fastrpc_channel_ctx *c;
	int count = test_domain >= CDSP_DOMAIN_ID ? 2 : 1;
	int ret;

	heap_attempts = attempts = 0;
	assert(!registered && !children);
	ret = fastrpc_rpmsg_probe(&rp);
	assert(ret == errors[fail]);
	assert(heap_attempts == (fail == NONE || fail == RESERVED));
	if (ret) {
		assert(!registered && !children && !rp.dev.data);
		assert(rp.dev.dma_mask == &original && rp.dev.coherent_dma_mask == 42);
		return;
	}
	c = rp.dev.data;
	assert(c->info_lock && c->accepting_users && c->secure == test_secure);
	assert(registered == count && children == 1);
	for (int i = 0; i < 2; i++) {
		struct file file = {.private_data = &nodes[i]};
		struct fastrpc_user *user;

		assert(nodes[i].miscdev == (count == 2 || i == test_secure));
		if (!nodes[i].miscdev)
			continue;
		assert(!fastrpc_device_open(NULL, &file));
		user = file.private_data;
		assert(user->cctx == c && user->is_secure_dev == i && c->refcount == 2);
		fastrpc_channel_ctx_put(c);
		free(user);
	}
	fastrpc_rpmsg_remove(&rp);
	assert(!c->rpdev && !registered && !children && !c->refcount);
	free(c);
}
int main(void)
{
	int cases = 0;
	for (test_domain = ADSP_DOMAIN_ID; test_domain <= GDSP_DOMAIN_ID; test_domain++) {
		for (int policy = 0; policy < 2; policy++) {
			test_secure = policy;
			for (fail = NONE; fail <= RESERVED; fail++) {
				if (test_domain < CDSP_DOMAIN_ID && fail == NODE2)
					continue;
				exercise();
				cases++;
			}
		}
	}
	assert(cases == 64);
	printf("FastRPC registration, admission and probe unwind: %d cases passed\n", cases);
}
