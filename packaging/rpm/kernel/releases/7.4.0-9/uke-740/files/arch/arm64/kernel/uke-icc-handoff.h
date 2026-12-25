/* SPDX-License-Identifier: GPL-2.0-only */
static int UKE_INIT uke_icc_handoff(void *fdt)
{
	static const struct { const char *path, *compatible; } owners[] = {
		{ "/soc/display-subsystem@ae00000", "qcom,sm7675-mdss" },
		{ "/soc/clock-controller@ade0000", "qcom,sm7675-camcc" },
		{ "/soc/qcom,bwmon-ddr@24091000", "qcom,sm7675-llcc-bwmon" },
		{ "/soc/qcom,bwmon-llcc@240B7300", "qcom,sm7675-cpu-bwmon" },
		{ "/soc/interconnect@17d90000", "qcom,sm7675-epss-l3" },
		{ "/soc/qcom,memlat", "xiaomi,uke-memlat" },
	};
	static const struct { const char *path, *compatible; } legacy[] = {
		{ "/soc/interconnect@16C0000", "qcom,cliffs-pcie_anoc" },
		{ "/soc/apps-smmu@15000000/pcie_qtb@16cd000", "qcom,qtb500" },
		{ "/soc/qcom,sde_rscc@af20000", "qcom,sde-rsc" },
		{ "/soc/qcom,gdsc@adf32bc", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf0004", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf0080", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf1004", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf2004", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf2054", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf3058", "qcom,gdsc" },
		{ "/soc/qcom,gdsc@adf30a8", "qcom,gdsc" },
		{ "/soc/qcom,dcvs", "qcom,dcvs" },
		{ "/soc/qcom,ddr-cdev", "qcom,ddr-cooling-device" },
	};
	static const char *const disabled[] = {
		"/soc/qcom,pcie@1c00000",
		"/soc/qcom,bps@ac2c000",
		"/soc/qcom,ipe0@ac42000",
		"/soc/qcom,ife0@ac62000",
		"/soc/qcom,ife1@ac71000",
		"/soc/qcom,ife2@ac80000",
		"/soc/qcom,sfe0@ac9e000",
		"/soc/qcom,sfe1@aca6000",
	};
	const fdt32_t *cooling;
	u32 cooling_handle;
	unsigned int i;
	int node, bytes, ret;

	/* Recognize the full Uke native ownership before changing the graph. */
	if (fdt_node_check_compatible(fdt, 0, "xiaomi,uke") ||
	    fdt_node_check_compatible(fdt, 0, "qcom,sm7675"))
		return 0;

	for (i = 0; i < ARRAY_SIZE(owners); i++) {
		node = fdt_path_offset(fdt, owners[i].path);
		if (node < 0 || uke_cpu_bwmon_status(fdt, node) ||
		    fdt_node_check_compatible(fdt, node, owners[i].compatible))
			return 0;
	}

	for (i = 0; i < ARRAY_SIZE(disabled); i++) {
		node = fdt_path_offset(fdt, disabled[i]);
		if (node < 0 || uke_cpu_bwmon_status(fdt, node) != 1)
			return 0;
	}

	for (i = 0; i < ARRAY_SIZE(legacy); i++) {
		node = fdt_path_offset(fdt, legacy[i].path);
		if (node < 0 || uke_cpu_bwmon_status(fdt, node) < 0 ||
		    fdt_node_check_compatible(fdt, node, legacy[i].compatible))
			return 0;
	}

	node = fdt_path_offset(fdt, "/soc/qcom,ddr-cdev");
	cooling_handle = fdt_get_phandle(fdt, node);
	for (node = fdt_next_node(fdt, -1, NULL); node >= 0;
	     node = fdt_next_node(fdt, node, NULL)) {
		cooling = (const fdt32_t *)fdt_getprop(fdt, node, "cooling-device", &bytes);
		if (!cooling || !cooling_handle)
			continue;
		for (i = 0; i < bytes / sizeof(*cooling); i++)
			if (fdt32_to_cpu(cooling[i]) == cooling_handle)
				return 0;
	}
	if (node != -FDT_ERR_NOTFOUND)
		return node;

	/*
	 * These vendor nodes have no native driver. Leaving them available
	 * keeps driver-core supplier synchronization pending and retains the
	 * interconnect boot votes. Keep native providers and their votes.
	 */
	for (i = 0; i < ARRAY_SIZE(legacy); i++) {
		node = fdt_path_offset(fdt, legacy[i].path);
		ret = fdt_setprop_string(fdt, node, "status", "disabled");
		if (ret)
			return ret;
	}

	return 0;
}
