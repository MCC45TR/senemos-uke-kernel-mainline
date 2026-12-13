// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <linux/fscrypt.h>
#include <sys/ioctl.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
static const void *memchr_inv(const void *ptr, int c, size_t n)
{
	const unsigned char *p = ptr;
	while (n--) {
		if (*p != c)
			return p;
		p++;
	}
	return NULL;
}
#define HKDF_CONTEXT_KEY_IDENTIFIER_FOR_RAW_KEY 1
#define HKDF_CONTEXT_KEY_IDENTIFIER_FOR_HW_WRAPPED_KEY 8
#include "uke-vold.h"

/* Exercise the little-endian Android v2 ABI independently of field names. */
static void check_vold_wire_request(void)
{
	const unsigned char wire[80] = { [0] = 2, [40] = 80, [76] = 1 };
	unsigned char expected[80] = { [0] = 2, [40] = 80, [48] = 1 };
	struct fscrypt_add_key_arg arg;

	static_assert(sizeof(arg) == sizeof(wire));
	static_assert(FS_IOC_ADD_ENCRYPTION_KEY == 0xc0506617UL);
	static_assert(offsetof(struct fscrypt_add_key_arg, key_spec.u.identifier) == 8);
	memcpy(&arg, wire, sizeof(arg));
	assert(!uke_vold_key_flags(&arg, true));
	assert(!memcmp(&arg, expected, sizeof(arg)));
}

int main(void)
{
	struct fscrypt_add_key_arg a = {
		.key_spec.type = FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER,
		.raw_size = 80,
		.__reserved[6] = FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED,
	};
	struct fscrypt_add_key_arg good = a;
	unsigned int i;

	check_vold_wire_request();
	assert(uke_wrapped_id_context(true) == 1);
	assert(uke_wrapped_id_context(false) == 8);
	assert(uke_vold_key_flags(&a, false) == -EINVAL);
	assert(!memcmp(&a, &good, sizeof(a)));
	for (i = 0; i < 6; i++) {
		a = good;
		a.__reserved[i] = 1;
		assert(uke_vold_key_flags(&a, true) == -EINVAL);
	}
	a = good;
	a.__reserved[6] = 2;
	assert(uke_vold_key_flags(&a, true) == -EINVAL);
	a = good;
	a.flags = 1;
	assert(uke_vold_key_flags(&a, true) == -EINVAL);
	a = good;
	a.key_id = 1;
	assert(uke_vold_key_flags(&a, true) == -EINVAL);
	a = good;
	a.key_spec.type = FSCRYPT_KEY_SPEC_TYPE_DESCRIPTOR;
	assert(uke_vold_key_flags(&a, true) == -EINVAL);
	a = good;
	assert(!uke_vold_key_flags(&a, true));
	assert(a.flags == FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED);
	assert(!memchr_inv(a.__reserved, 0, sizeof(a.__reserved)));
	assert(!uke_vold_key_flags(&a, false));
	assert(a.flags == FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED);
	a.flags = 0;
	assert(!uke_vold_key_flags(&a, true));
	assert(!a.flags);
	return 0;
}
