/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RPMH_UKE_CONFIG_H__
#define __RPMH_UKE_CONFIG_H__

/* The Uke implementation has five groups of at most three TCS entries. */
static inline int rpmh_uke_tcs_fits(unsigned int offset, unsigned int count,
				    unsigned int hardware_max)
{
	return count <= 3 && offset <= 15 && count <= 15 - offset &&
	       offset <= hardware_max && count <= hardware_max - offset;
}

#endif
