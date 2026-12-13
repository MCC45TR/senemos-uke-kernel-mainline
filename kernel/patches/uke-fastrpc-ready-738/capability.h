// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
struct fastrpc_channel_ctx {
	pthread_mutex_t info_lock;
	bool accepting_users, valid_attributes;
	u32 dsp_attributes[FASTRPC_MAX_DSP_ATTRIBUTES];
};
struct fastrpc_user { struct fastrpc_channel_ctx *cctx; };
struct fastrpc_ioctl_capability { u32 unused, attribute_id, capability, reserved[4]; };
struct fastrpc_invoke_args { u64 ptr, length; int fd; };
#define __user
#define GFP_KERNEL 0
#define kfree(p) free(p)
#define kzalloc(n, flags) (oom ? NULL : calloc(1, n))
#define smp_load_acquire(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define mutex_unlock(p) assert(!pthread_mutex_unlock(p))
#define copy_from_user(dst, src, size) (read_fail ? 1 : (memcpy(dst,src,size), 0))
#define copy_to_user(dst, src, size) (write_fail ? 1 : (memcpy(dst,src,size), 0))
#define FASTRPC_SCALARS(fn, in, out) ((fn)<<24 | (in)<<16 | (out)<<8)
#define dev_info(...) ((void)0)
#define dev_err(...) ((void)0)
static int oom, read_fail, write_fail, rpc_result, calls, interrupted, late;
static pthread_barrier_t begin;
static inline int mutex_lock_interruptible(pthread_mutex_t *lock)
{
	if (interrupted)
		return -EINTR;
	assert(!pthread_mutex_lock(lock));
	return 0;
}
static int fastrpc_internal_invoke(struct fastrpc_user *fl, u32 kernel, u32 handle,
				   u32 sc, struct fastrpc_invoke_args *args)
{
	assert(kernel && handle == 2 && sc == FASTRPC_SCALARS(0, 1, 1));
	assert(args[0].fd == -1 && args[1].fd == -1);
	assert(args[0].length == sizeof(u32) && *(u32 *)args[0].ptr == 255);
	assert(args[1].length == 255 * sizeof(u32));
	calls++;
	for (u32 i = 1; i < 256; i++)
		((u32 *)args[1].ptr)[i - 1] = i + calls * 1000;
	if (late)
		__atomic_store_n(&fl->cctx->accepting_users, false, __ATOMIC_RELEASE);
	return rpc_result;
}
