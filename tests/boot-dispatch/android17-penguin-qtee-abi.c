// SPDX-License-Identifier: MIT
// Cross-compile only. Compare the wire layout without invoking a TEE.
#include <linux/tee.h>
#if !defined(__aarch64__) || !defined(__AARCH64EL__)
#error Expected little-endian AArch64
#endif
#define FIELD(t, f) __builtin_offsetof(struct t, f), sizeof(((struct t *)0)->f)
#define LAYOUT(t) sizeof(struct t), _Alignof(struct t)
#define PARAMS(t) FIELD(t, num_params), __builtin_offsetof(struct t, params)
_Static_assert(sizeof(void *) == 8, "LP64");
_Static_assert(sizeof(struct tee_ioctl_object_invoke_arg) ==
               __builtin_offsetof(struct tee_ioctl_object_invoke_arg, params),
               "libqcomtee appends parameters immediately after the header");
#ifdef SENEMOS
// The pinned dispatcher requests ten object arguments plus a metadata slot.
_Static_assert(TEE_MAX_ARG_SIZE >= sizeof(struct tee_iocl_supp_recv_arg) +
               11 * sizeof(struct tee_ioctl_param), "callback receive capacity");
_Static_assert(TEE_MAX_ARG_SIZE >= sizeof(struct tee_iocl_supp_send_arg) +
               11 * sizeof(struct tee_ioctl_param), "callback response capacity");
_Static_assert(TEE_MAX_ARG_SIZE >= sizeof(struct tee_ioctl_object_invoke_arg) +
               10 * sizeof(struct tee_ioctl_param), "object invoke capacity");
#endif
__attribute__((section(".uke_tee"))) const unsigned long long layout[] = {
    TEE_IMPL_ID_QTEE, TEE_GEN_CAP_PRIVILEGED, TEE_GEN_CAP_OBJREF,
    TEE_IOC_VERSION, TEE_IOC_SHM_ALLOC, TEE_IOC_OBJECT_INVOKE,
    TEE_IOC_SUPPL_RECV, TEE_IOC_SUPPL_SEND,
    TEE_IOCTL_PARAM_ATTR_META, TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INOUT,
    TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_OUTPUT,
    TEE_IOCTL_PARAM_ATTR_TYPE_UBUF_INPUT, TEE_IOCTL_PARAM_ATTR_TYPE_UBUF_OUTPUT,
    TEE_IOCTL_PARAM_ATTR_TYPE_OBJREF_INPUT, TEE_IOCTL_PARAM_ATTR_TYPE_OBJREF_OUTPUT,
    LAYOUT(tee_ioctl_version_data), FIELD(tee_ioctl_version_data, impl_id),
    FIELD(tee_ioctl_version_data, impl_caps), FIELD(tee_ioctl_version_data, gen_caps),
    LAYOUT(tee_ioctl_shm_alloc_data), FIELD(tee_ioctl_shm_alloc_data, size),
    FIELD(tee_ioctl_shm_alloc_data, flags), FIELD(tee_ioctl_shm_alloc_data, id),
    LAYOUT(tee_ioctl_buf_data), FIELD(tee_ioctl_buf_data, buf_ptr), FIELD(tee_ioctl_buf_data, buf_len),
    LAYOUT(tee_ioctl_param), FIELD(tee_ioctl_param, attr), FIELD(tee_ioctl_param, a),
    FIELD(tee_ioctl_param, b), FIELD(tee_ioctl_param, c),
    LAYOUT(tee_ioctl_object_invoke_arg),
#ifdef MINKADAPTOR
    FIELD(tee_ioctl_object_invoke_arg, object),
#else
    FIELD(tee_ioctl_object_invoke_arg, id),
#endif
    FIELD(tee_ioctl_object_invoke_arg, op), FIELD(tee_ioctl_object_invoke_arg, ret),
    PARAMS(tee_ioctl_object_invoke_arg),
    LAYOUT(tee_iocl_supp_recv_arg), FIELD(tee_iocl_supp_recv_arg, func), PARAMS(tee_iocl_supp_recv_arg),
    LAYOUT(tee_iocl_supp_send_arg), FIELD(tee_iocl_supp_send_arg, ret), PARAMS(tee_iocl_supp_send_arg),
};
