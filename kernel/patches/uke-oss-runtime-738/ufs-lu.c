// SPDX-License-Identifier: GPL-2.0-only
/* Exercise ufshcd_lu_init() with synthetic unit descriptors, without I/O. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
struct scsi_device { int lun, depth; };
struct ufs_hba {
	int nutrs;
	struct {
		u8 bqueuedepth, max_lu_supported;
		bool f_power_on_wp_en, is_lu_power_on_wp, b_advanced_rpmb_en;
		unsigned int rpmb_region_size[4], wspecversion;
	} dev_info;
};

/* Synthetic field indices. The test uses only the LU queue field. */
enum {
	UNIT_DESC_PARAM_LU_Q_DEPTH, UNIT_DESC_PARAM_LU_WR_PROTECT,
	UNIT_DESC_PARAM_UNIT_INDEX, RPMB_UNIT_DESC_PARAM_REGION_EN,
	RPMB_UNIT_DESC_PARAM_REGION0_SIZE, RPMB_UNIT_DESC_PARAM_REGION1_SIZE,
	RPMB_UNIT_DESC_PARAM_REGION2_SIZE, RPMB_UNIT_DESC_PARAM_REGION3_SIZE,
	RPMB_UNIT_DESC_PARAM_LOGICAL_BLK_COUNT, RPMB_UNIT_DESC_PARAM_LOGICAL_BLK_SIZE,
	QUERY_DESC_MAX_SIZE
};
#define UFS_UPIU_RPMB_WLUN 0xc4
#define UFS_LU_POWER_ON_WP 1
#define BIT(n) (1U << (n))
#define SZ_128K 131072
#define get_unaligned_be64(p) (assert(0), UINT64_C(0))
#define dev_dbg(...) ((void)0)
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define ufshcd_scsi_to_upiu_lun(n) (n)
#define kzalloc(len, flags) alloc_desc(len)

static u8 buffer[QUERY_DESC_MAX_SIZE], per_lu;
static int fault;
static bool allocated;

static u8 *alloc_desc(int size)
{
	assert(size == sizeof(buffer) && !allocated);
	if (fault == -ENOMEM)
		return NULL;
	allocated = true;
	memset(buffer, 0, size);
	return buffer;
}

static void kfree(u8 *buf)
{
	assert(buf == buffer && allocated);
	allocated = false;
}

static int ufshcd_read_unit_desc_param(struct ufs_hba *hba, u8 lun, int index, u8 *buf, int size)
{
	assert(hba && !lun && !index && allocated && size == sizeof(buffer));
	buf[UNIT_DESC_PARAM_LU_Q_DEPTH] = per_lu;
	return fault;
}

static void scsi_change_queue_depth(struct scsi_device *dev, int depth)
{
	assert(!dev->depth && !allocated);
	dev->depth = depth;
}

#include "ufs-lu-under-test.h"
enum upiu_response_transaction { UPIU_TRANSACTION_RESPONSE = 0x21 };
enum { SAM_STAT_BUSY = 8, SAM_STAT_TASK_SET_FULL = 0x28, OCS_MISMATCH_RESP_UPIU_SIZE = 4 };
struct utp_upiu_rsp {
	struct {
		u8 transaction_code, lun, ehs_length, task_tag, status;
		uint16_t data_segment_length;
	} header;
};
struct lrb { struct utp_upiu_rsp *ucd_rsp_ptr; u8 lun; };
#define dev_warn_ratelimited(...) ((void)0)
#define fallthrough __attribute__((fallthrough))

#include "ufs-rsp-under-test.h"

static int completion(int ocs, bool cqe, struct utp_upiu_rsp *reply)
{
	struct lrb request = { reply, 3 };
	struct lrb *lrbp = &request;
	int tag = 0x30, result, scsi_status;

	switch (ocs) {
#include "ufs-ocs-under-test.h"
	default:
		result = -EIO;
	}
	return result;
}

static void check_completion(void)
{
	unsigned int requeue = 0;

	for (int mask = 0; mask < 128; mask++) {
		for (int status = 0; status < 256; status++) {
			struct utp_upiu_rsp reply = { .header = {
				.transaction_code = mask & 1 ? 0x21 : 0x3f,
				.lun = mask & 2 ? 3 : 4,
				.task_tag = mask & 4 ? 0x30 : 0x31,
				.ehs_length = mask & 8 ? 0 : 1,
				.data_segment_length = mask & 16 ? 0 : 18,
				.status = status,
			} };
			int ret = completion(mask & 32 ? 4 : 5, mask & 64, &reply);

			if (mask == 127 && (status == 0x08 || status == 0x28)) {
				assert(ret == status);
				requeue++;
			} else {
				assert(ret == -EIO);
			}
		}
	}
	assert(requeue == 2);
	puts("UFS: 32768 completion combinations, only matching BUSY and TASK SET FULL requeued");
}


static void check(int slots, u8 shared, u8 depth, int error)
{
	struct ufs_hba hba = { .nutrs = slots, .dev_info.bqueuedepth = shared };
	struct scsi_device dev = { 0 };
	int expected = shared;

	fault = error;
	per_lu = depth;
	if (!error && depth)
		expected = depth;
	if (!expected || expected > slots)
		expected = slots;
	if (error == -EOPNOTSUPP)
		expected = 1;
	ufshcd_lu_init(&hba, &dev);
	if (dev.depth != expected)
		fprintf(stderr, "host %d shared %d LU %d error %d expected %d got %d\n",
			slots, shared, depth, error, expected, dev.depth);
	assert(dev.depth == expected && !allocated);
}

int main(void)
{
	unsigned int ok = 0, failed = 0;

	check_completion();
	check(63, 32, 0, -EIO);
	for (int slots = 1; slots <= 256; slots++) {
		for (int shared = 0; shared <= 255; shared++) {
			check(slots, shared, 255, -ENOMEM);
			check(slots, shared, 255, -EIO);
			check(slots, shared, 255, -ETIMEDOUT);
			check(slots, shared, 255, -EOPNOTSUPP);
			failed += 4;
			for (int depth = 0; depth <= 255; depth++) {
				check(slots, shared, depth, 0);
				ok++;
			}
		}
	}
	printf("UFS: %u queue limits and %u descriptor failures passed\n", ok, failed);
}
