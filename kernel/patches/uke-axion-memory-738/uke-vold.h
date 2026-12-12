// SPDX-License-Identifier: GPL-2.0-only
/* Android 14 GKI placed the wrapped-key bit in the last word before raw[]. */
#ifndef UKE_VOLD_H
#define UKE_VOLD_H

static inline int uke_vold_key_flags(struct fscrypt_add_key_arg *arg,
				    bool inline_f2fs)
{
	const unsigned int last = ARRAY_SIZE(arg->__reserved) - 1;

	static_assert(offsetof(struct fscrypt_add_key_arg, flags) == 48);
	static_assert(offsetof(struct fscrypt_add_key_arg, raw) == 80);
	static_assert(offsetof(struct fscrypt_add_key_arg, __reserved[6]) == 76);

	/* Leave the standard UAPI and its validation entirely to fscrypt. */
	if (!arg->__reserved[last])
		return 0;
	if (!inline_f2fs || arg->flags || arg->key_id ||
	    arg->key_spec.type != FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER ||
	    arg->__reserved[last] != FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED ||
	    memchr_inv(arg->__reserved, 0, last * sizeof(arg->__reserved[0])))
		return -EINVAL;

	/* Only normalize the ABI. Keep the upstream hardware
	 * secret derivation, key sizes, permissions and key wiping intact.
	 */
	arg->flags = FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED;
	arg->__reserved[last] = 0;
	return 0;
}

/*
 * Android common 7167ec4a7600, fs/crypto/keyring.c. Old vold derives
 * identifiers from the hardware-derived secret with HKDF info byte 1.
 * This affects identifiers only. Key material never leaves the ICE path
 * for contents encryption. Native wrapped requests retain their own domain.
 */
static inline unsigned char uke_wrapped_id_context(bool android_compat)
{
	return android_compat ? HKDF_CONTEXT_KEY_IDENTIFIER_FOR_RAW_KEY :
				HKDF_CONTEXT_KEY_IDENTIFIER_FOR_HW_WRAPPED_KEY;
}
#endif
