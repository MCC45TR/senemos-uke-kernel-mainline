// SPDX-License-Identifier: GPL-2.0-only
static int request(struct fastrpc_channel_ctx *ctx, u32 i, int expected)
{
	struct fastrpc_user file = { ctx };
	struct fastrpc_ioctl_capability cap = { .attribute_id = i, .capability = 42 };
	int rc = fastrpc_get_dsp_info(&file, (void *)&cap);

	assert(rc == expected);
	if (expected)
		assert(cap.capability == 42);
	return cap.capability;
}

struct caller { struct fastrpc_channel_ctx *ctx; int attribute; };
static void *query(void *opaque)
{
	struct caller *caller = opaque;
	int r = pthread_barrier_wait(&begin);

	assert(!r || r == PTHREAD_BARRIER_SERIAL_THREAD);
	assert(request(caller->ctx, caller->attribute, 0) == 1000 + caller->attribute);
	return NULL;
}

int main(void)
{
	struct fastrpc_channel_ctx ctx = { .info_lock = PTHREAD_MUTEX_INITIALIZER };
	struct caller users[16];
	pthread_t workers[16];

	request(&ctx, 256, -EOVERFLOW);
	request(&ctx, UINT32_MAX, -EOVERFLOW);
	read_fail = 1;
	request(&ctx, 0, -EFAULT);
	read_fail = 0;
	request(&ctx, 1, -EPIPE);
	ctx.accepting_users = true;
	interrupted = 1;
	request(&ctx, 2, -EINTR);
	interrupted = 0;
	oom = 1;
	request(&ctx, 3, -ENOMEM);
	oom = 0;
	assert(!calls);
	assert(!pthread_barrier_init(&begin, NULL, 16));
	for (int i = 0; i < 16; i++) {
		users[i] = (struct caller){ &ctx, i + 1 };
		assert(!pthread_create(&workers[i], NULL, query, &users[i]));
	}
	for (int i = 0; i < 16; i++)
		assert(!pthread_join(workers[i], NULL));
	assert(!pthread_barrier_destroy(&begin));
	assert(calls == 1 && ctx.valid_attributes);
	for (int i = 0; i < 256; i++)
		assert(request(&ctx, i, 0) == (i ? 1000 + i : 0));
	write_fail = 1;
	request(&ctx, 7, -EFAULT);
	write_fail = 0;
	ctx.accepting_users = false;
	request(&ctx, 4, -EPIPE);
	assert(calls == 1);
	assert(!pthread_mutex_destroy(&ctx.info_lock));

	struct fastrpc_channel_ctx next = {
		.info_lock = PTHREAD_MUTEX_INITIALIZER, .accepting_users = true
	};
	rpc_result = DSP_UNSUPPORTED_API;
	request(&next, 0, -EOPNOTSUPP);
	rpc_result = -EIO;
	request(&next, 3, -EIO);
	assert(!next.valid_attributes && calls == 3);
	rpc_result = 0;
	late = 1;
	request(&next, 1, -EPIPE);
	assert(!next.valid_attributes && !next.dsp_attributes[1] && calls == 4);
	assert(!pthread_mutex_destroy(&next.info_lock));
	struct fastrpc_channel_ctx retry = {
		.info_lock = PTHREAD_MUTEX_INITIALIZER, .accepting_users = true
	};
	late = 0;
	assert(request(&retry, 7, 0) == 5007);
	assert(!pthread_mutex_destroy(&retry.info_lock));
	puts("FastRPC capability: 16 readers, one fetch, 256 slots, faults and removal passed");
}
