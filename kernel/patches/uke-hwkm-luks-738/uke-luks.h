/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_LUKS_H
#define UKE_LUKS_H
#include <linux/ioctl.h>
#include <linux/types.h>

/* Fixed little-endian AArch64 ABI. uuid is canonical lower-case ASCII. */
struct uke_luks {
	__s32 disk_fd;
	__u8 uuid[36];
	__u8 wrapped[100];
	__u8 slot_key[32];
};

#define UKE_LUKS_NEW  _IOWR(0xb9, 0x38, struct uke_luks)
#define UKE_LUKS_OPEN _IOWR(0xb9, 0x39, struct uke_luks)
#endif
