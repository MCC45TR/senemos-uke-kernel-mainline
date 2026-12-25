// SPDX-License-Identifier: GPL-2.0-only
/* Userspace fixture. Only the blk-crypto boundary and HMAC implementation
 * are doubled. Test the exact derivation routine extracted from the driver. */
#include <assert.h>
#include <errno.h>
#include <openssl/hmac.h>
#include <stdbool.h>
#include <string.h>
#include "uke-luks.h"

typedef unsigned char u8;
#define BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE 128
#define BLK_CRYPTO_SW_SECRET_SIZE 32
#define SHA256_DIGEST_SIZE 32
struct blk_crypto_profile { int fault, calls; };
struct block_device { struct blk_crypto_profile *crypto_profile; int block_size; };
#define bdev_get_queue(bdev) (bdev)
#define bdev_logical_block_size(bdev) ((bdev)->block_size)
static const void *memchr_inv(const void *buf, int value, size_t len)
{
	const u8 *p = buf;
	while (len--) {
		if (*p != value)
			return p;
		p++;
	}
	return NULL;
}
static void hmac_sha256_usingrawkey(const u8 *key, size_t size, const u8 *in, size_t n, u8 *out)
{
	assert(HMAC(EVP_sha256(), key, size, in, n, out, NULL));
}
static int blk_crypto_generate_key(struct blk_crypto_profile *p, u8 *out)
{
	p->calls++;
	memset(out, p->fault == 3 ? 0 : 7, 100);
	return p->fault == 1 ? -EIO : p->fault == 2 ? 99 : 100;
}
static int blk_crypto_prepare_key(struct blk_crypto_profile *p, const u8 *in, int size, u8 *out)
{
	p->calls++;
	assert(size == 100);
	if (p->fault == 4 || in[0] != 7)
		return -EBADMSG;
	memset(out, 9, 100);
	return p->fault == 5 ? 101 : 100;
}
static int blk_crypto_derive_sw_secret(struct block_device *b, const u8 *in, int size, u8 *out)
{
	struct blk_crypto_profile *p = b->crypto_profile;
	p->calls++;
	assert(size == 100 && in[0] == 9);
	for (int i = 0; i < 32; ++i)
		out[i] = p->fault == 7 ? 0 : i;
	return p->fault == 6 ? -EIO : 0;
}
#include "derive.inc"

int main(void)
{
	assert(selected_root("rw root=PARTLABEL=linux quiet", "linux"));
	assert(selected_root("root=PARTLABEL=userdata", "userdata"));
	assert(!selected_root("root=PARTLABEL=linux", "userdata"));
	assert(!selected_root("root=PARTLABEL=linux root=PARTLABEL=linux", "linux"));
	assert(!selected_root("root=/dev/sda root=PARTLABEL=linux", "linux"));
	assert(!selected_root("root=PARTLABEL=super", "super"));
	assert(!selected_root("root=PARTLABEL=linux2", "linux"));
	assert(!selected_root("other.root=PARTLABEL=linux", "linux"));
	// Independent RFC 5869 HKDF-SHA256 result for IKM 00..1f.
	const u8 expected[32] = {
		0xcf,0xca,0x84,0xab,0x12,0x8c,0x35,0xe5,0x78,0xe2,0x37,0x16,0x13,0xd8,0x83,0x9b,
		0xca,0xe1,0xb8,0x60,0xa7,0x60,0x4b,0xee,0x1b,0x4a,0x9e,0x73,0x90,0xf0,0xdf,0x5b
	};
	struct blk_crypto_profile p = {0};
	struct block_device disk = {&p,4096};
	struct luks_work work = {0};
	memcpy(work.req.uuid, "12345678-1234-4234-a234-123456789abc", 36);
	assert(!derive_slot(&work, &disk, true));
	assert(!memcmp(work.req.slot_key, expected, 32) && p.calls == 3);
	assert(derive_slot(&work, &disk, true) == -EINVAL);
	assert(!derive_slot(&work, &disk, false) && p.calls == 5);
	assert(!memcmp(work.req.slot_key, expected, 32));
	work.req.uuid[0] = '2';
	assert(!derive_slot(&work, &disk, false));
	assert(memcmp(work.req.slot_key, expected, 32));
	work.req.wrapped[0] ^= 1;
	assert(derive_slot(&work, &disk, false) == -EBADMSG);
	for (p.fault = 1; p.fault <= 7; ++p.fault) {
		memset(&work, 0, sizeof(work));
		p.calls = 0;
		assert(derive_slot(&work, &disk, true) < 0);
		assert(!memchr_inv(work.req.slot_key, 0, sizeof(work.req.slot_key)));
		assert(p.calls == (p.fault <= 3 ? 1 : p.fault <= 5 ? 2 : 3));
	}
	disk.block_size = 512;
	assert(derive_slot(&work, &disk, false) == -EOPNOTSUPP);
	disk.crypto_profile = NULL;
	assert(derive_slot(&work, &disk, false) == -EOPNOTSUPP);
	return 0;
}
