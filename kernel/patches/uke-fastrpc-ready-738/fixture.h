// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
enum { ADSP_DOMAIN_ID, MDSP_DOMAIN_ID, SDSP_DOMAIN_ID, CDSP_DOMAIN_ID, GDSP_DOMAIN_ID };
enum fault { NONE, ALLOCATION, DMA, POPULATE, NODE1, NODE2, RESERVED };
static enum fault fail;
static int registered, children, attempts, heap_attempts, test_domain;
static bool test_secure;
struct inode { int unused; };
struct file { void *private_data; };
struct device {
	u64 *dma_mask, coherent_dma_mask;
	void *of_node;
	struct fastrpc_channel_ctx *data;
};
struct rpmsg_device { struct device dev; };
struct fastrpc_soc_data { bool poll_mode_supported; };
struct fastrpc_device { int miscdev; bool secure; struct fastrpc_channel_ctx *cctx; };
struct fastrpc_buf { int node; };
struct qcom_scm_vmperm { int vmid, perm; };
struct fastrpc_channel_ctx {
	int info_lock;
	struct rpmsg_device *rpdev;
	struct fastrpc_device *fdevice, *secure_fdevice;
	struct { int vmid, perm; } vmperms[4];
	const struct fastrpc_soc_data *soc_data;
	bool accepting_users, secure, unsigned_support, poll_mode_supported;
	int domain_id, vmcount, ctx_seq, refcount, users, invoke_interrupted_mmaps, lock, ctx_idr;
	u64 dma_mask, remote_heap_addr, remote_heap_size;
};
struct fastrpc_user {
	int lock, mutex, pending, maps, mmaps, user, refcount;
	struct fastrpc_channel_ctx *cctx;
	bool is_secure_dev;
	void *sctx;
};

static struct fastrpc_soc_data soc;
static struct fastrpc_device nodes[2];
#define FASTRPC_MAX_VMIDS 4
#define QCOM_SCM_PERM_RWX 7
#define EPROBE_DEFER 517
#define DMA_BIT_MASK(bits) ((1ULL << (bits)) - 1)
#define dev_info(...) ((void)0)
#define dev_err(...) ((void)0)
#define of_property_read_string(node, key, out) (*(out) = "test_domain", 0)
#define of_reserved_mem_device_init_by_idx(...) (0)
#define of_property_read_variable_u32_array(node, key, v, ...) (*(v) = 7, 1)
#define fastrpc_get_domain_id(d) (test_domain)
#define qcom_scm_is_available() (true)
#define device_get_match_data(d) (&soc)
#define of_property_read_bool(...) (!test_secure)
#define of_machine_get_match(x) (false)
#define kzalloc_obj(x) (fail == ALLOCATION ? NULL : calloc(1, sizeof(x)))
#define kfree(x) free(x)
#define kref_init(x) (*(x) = 1)
#define atomic_set(x, n) (*(x) = (n))
#define spin_lock_init(x) (*(x) = 1)
#define spin_lock_irqsave(x, flags) do { assert(*(x)); (flags) = 1; } while (0)
#define spin_unlock_irqrestore(x, flags) assert((flags) == 1)
#define mutex_init(x) (*(x) = 1)
#define mutex_destroy(x) (*(x) = 0)
#define INIT_LIST_HEAD(x) (*(x) = 1)
#define idr_init(x) (*(x) = 1)
#define idr_destroy(x) assert(*(x) == 1)
#define smp_load_acquire(x) __atomic_load_n(x, __ATOMIC_ACQUIRE)
#define smp_store_release(x, v) __atomic_store_n(x, v, __ATOMIC_RELEASE)
#define dev_set_drvdata(d, v) ((d)->data = (v))
#define miscdev_to_fdevice(x) (x)
#define fastrpc_channel_ctx_get(c) ((c)->refcount++)
#define fastrpc_channel_ctx_put(c) ((c)->refcount--)
#define fastrpc_session_alloc(f) ((void *)(f))
#define list_add_tail(a, b) assert(*(a) == 1 && *(b) == 1)

static int fastrpc_device_open(struct inode *, struct file *);
static int dma_set_mask_and_coherent(struct device *dev, u64 mask)
{
	assert(mask == 0xffffffff);
	*dev->dma_mask = mask;
	dev->coherent_dma_mask = mask;
	return fail == DMA ? -EIO : 0;
}
static int populate(struct device *dev)
{
	struct fastrpc_channel_ctx *c = dev->data;

	assert(c && c->rpdev && c->refcount == 1 && c->lock && c->ctx_idr);
	assert(c->domain_id == test_domain && !c->accepting_users);
	assert(!registered && !children && c->dma_mask == 0xffffffff);
	children++;
	return fail == POPULATE ? -EAGAIN : 0;
}
#define of_platform_populate(n, x, y, d) populate(d)
static void of_platform_depopulate(struct device *dev)
{
	assert(dev->data && !dev->data->accepting_users);
	assert(!registered && children == 1);
	children--;
}
static int fastrpc_device_register(struct device *dev, struct fastrpc_channel_ctx *c,
				   bool sec, const char *name)
{
	struct fastrpc_device *node = &nodes[sec];
	struct file file = {.private_data = node};

	assert(name && dev->data == c && children && !c->accepting_users);
	assert(c->unsigned_support == (test_domain >= CDSP_DOMAIN_ID));
	++attempts;
	if ((attempts == 1 && fail == NODE1) || (attempts == 2 && fail == NODE2))
		return -EEXIST;
	assert(!node->miscdev);
	node->miscdev = 1;
	node->secure = sec;
	node->cctx = c;
	registered++;
	if (sec)
		c->secure_fdevice = node;
	else
		c->fdevice = node;
	assert(fastrpc_device_open(NULL, &file) == -ENODEV);
	assert(file.private_data == node && c->refcount == 1);
	return 0;
}
static void misc_deregister(int *n)
{
	struct fastrpc_device *node = n == &nodes[1].miscdev ? &nodes[1] : &nodes[0];
	struct file file = {.private_data = node};

	assert(*n == 1 && registered > 0 && node->cctx->rpdev);
	assert(fastrpc_device_open(NULL, &file) == -ENODEV);
	*n = 0;
	registered--;
}
static int fastrpc_init_reserved_mem(struct fastrpc_channel_ctx *c, struct device *d, int id)
{
	assert(c == d->data && id == test_domain && !c->accepting_users);
	assert(registered == (test_domain >= CDSP_DOMAIN_ID ? 2 : 1));
	heap_attempts++;
	return fail == RESERVED ? -EPERM : 0;
}

#define dev_get_drvdata(d) ((d)->data)
#define list_for_each_entry(v, h, f) for ((v) = NULL; (v); (v) = NULL)
#define list_for_each_entry_safe(v, n, h, f) for ((n) = NULL, (v) = NULL; (v); (v) = (n))
#define list_del(n) assert(0)
#define fastrpc_notify_users(u) assert(0)
#define QCOM_SCM_VMID_HLOS 1
#define BIT(b) (1ULL << (b))
#define qcom_scm_assign_mem(addr, len, src, dst, n) ((void)(src), (void)(dst), -EINVAL)
