/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _UKE_CPUCP_LOG_WINDOW_H
#define _UKE_CPUCP_LOG_WINDOW_H

#define UKE_CPUCP_LOG_BANK_BYTES 0x10000U
#define UKE_CPUCP_LOG_HEADER_BYTES 4U

struct uke_cpucp_log_window {
	unsigned int bank;
	u32 offset;
	u32 length;
};

static inline int uke_cpucp_log_window(u32 marker,
				       struct uke_cpucp_log_window *window)
{
	if (marker <= UKE_CPUCP_LOG_HEADER_BYTES)
		return -ENODATA;
	if (marker > 2 * UKE_CPUCP_LOG_BANK_BYTES)
		return -EBADMSG;

	if (marker <= UKE_CPUCP_LOG_BANK_BYTES) {
		window->bank = 0;
		window->offset = UKE_CPUCP_LOG_HEADER_BYTES;
		window->length = marker - UKE_CPUCP_LOG_HEADER_BYTES;
	} else {
		window->bank = 1;
		window->offset = 0;
		window->length = marker - UKE_CPUCP_LOG_BANK_BYTES;
	}
	return 0;
}

#endif
