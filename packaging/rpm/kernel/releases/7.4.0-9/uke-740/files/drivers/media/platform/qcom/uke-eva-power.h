/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_EVA_POWER_H
#define UKE_EVA_POWER_H

#include <linux/clk.h>

struct device;
struct dev_pm_domain_list;
struct icc_path;
struct reset_control;
struct uke_eva_pas;
struct uke_eva_vpu5;

enum uke_eva_shutdown {
	UKE_EVA_STOP_PREPARE,
	UKE_EVA_STOP_BUS_ASSERT,
	UKE_EVA_STOP_ENGINE_ASSERT,
	UKE_EVA_STOP_BUS_RELEASE,
	UKE_EVA_STOP_ENGINE_RELEASE,
	UKE_EVA_STOP_AON_PREPARE,
	UKE_EVA_STOP_XO_ASSERT,
	UKE_EVA_STOP_XO_RELEASE,
	UKE_EVA_STOP_SUPPLIERS,
};

struct uke_eva_power {
	struct device *dev;
	struct dev_pm_domain_list *domains;
	struct icc_path *config_path;
	struct icc_path *memory_path;
	struct reset_control *bus_reset;
	struct reset_control *engine_reset;
	struct reset_control *xo;
	struct clk_bulk_data controller[2];
	struct clk_bulk_data execution[2];
	unsigned long owned;
	int domain_error;
	enum uke_eva_shutdown stop_phase;
	bool powered;
};

int uke_eva_power_get(struct device *dev, struct uke_eva_power *power);
int uke_eva_power_on(struct uke_eva_power *power, const struct uke_eva_pas *pas);
/* Unwind a partial bootstrap before the controller has been brought up. */
int uke_eva_power_off(struct uke_eva_power *power);
/* Requires successful PAS retirement or an unpublished bootstrap. */
int uke_eva_power_shutdown(struct uke_eva_power *power, struct uke_eva_vpu5 *link);

#endif
