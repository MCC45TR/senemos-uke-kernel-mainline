/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CAMSS_IFE860_RT_CDM_H__
#define __CAMSS_IFE860_RT_CDM_H__

#include <linux/types.h>

struct device;
struct ife860_lsc_tables;
struct ife860_caf_grid;
struct ife860_rt_cdm_request;

/* Return the linked supplier, NULL when disabled, or a probe error. */
struct device *camss_ife860_rt_cdm_link(struct device *consumer);

/*
 * The caller holds a managed link to the CDM supplier throughout the
 * request lifetime. Preparing a request allocates and fills its DMA
 * buffer, leaving the engine untouched.
 */
struct ife860_rt_cdm_request *
camss_ife860_rt_cdm_prepare_lsc(struct device *supplier,
				const struct ife860_lsc_tables *tables, const u32 *registers,
				unsigned int ife, unsigned int bank, bool enable,
				unsigned int tag);
void camss_ife860_rt_cdm_release_lsc(struct ife860_rt_cdm_request *request);

/*
 * Load the LSC bank and arm its shadow enable while the selected IFE pixel
 * path is quiescent. Success means both commands completed and drained.
 * The caller holds the supplier link and latches the IFE only on success.
 */
int camss_ife860_rt_cdm_upload_lsc(struct device *supplier,
				   const struct ife860_lsc_tables *tables, const u32 *registers,
				   unsigned int ife, unsigned int bank);

/* Load the fitted window and filters while the IFE is quiescent. */
int camss_ife860_rt_cdm_upload_caf(struct device *supplier, unsigned int ife,
				   u32 width, u32 height, struct ife860_caf_grid *grid);

#endif
