/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_UKE_MI_FC2_H
#define _UAPI_UKE_MI_FC2_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define UKE_MI_FC2_VERSION	4
#define UKE_MI_FC2_DATA_SIZE	16

enum uke_mi_fc2_operation {
	UKE_MI_FC2_START = 1,
	UKE_MI_FC2_QUERY_VERSION,
	UKE_MI_FC2_QUERY_VOLTAGE,
	UKE_MI_FC2_QUERY_TEMPERATURE,
	UKE_MI_FC2_READ_METADATA,
	UKE_MI_FC2_SEED,
	UKE_MI_FC2_CHALLENGE,
	UKE_MI_FC2_READ_PROOF,
	UKE_MI_FC2_REJECT,
	UKE_MI_FC2_STOP,
	UKE_MI_FC2_ACCEPT,
	UKE_MI_FC2_OBSERVE_PEER,
};

struct uke_mi_fc2_epoch {
	__aligned_u64 instance;
	__u32 firmware;
	__u32 source;
};

/* OBSERVE_PEER outputs matching request and observation times, not peer proof. */
struct uke_mi_fc2_peer_times {
	__aligned_u64 dispatch_ack_ns;
	__aligned_u64 phase_read_ns;
};

struct uke_mi_fc2_request {
	__u32 version;
	__u32 operation;
	__u32 value;
	__u32 reserved;
	struct uke_mi_fc2_epoch epoch;
	__u8 data[UKE_MI_FC2_DATA_SIZE];
};

#define UKE_MI_FC2_EXCHANGE	_IOWR('U', 0x91, struct uke_mi_fc2_request)

#endif
