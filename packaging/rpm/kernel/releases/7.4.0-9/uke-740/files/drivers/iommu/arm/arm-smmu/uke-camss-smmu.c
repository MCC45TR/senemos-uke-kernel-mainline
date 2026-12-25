// SPDX-License-Identifier: GPL-2.0-only
/* Uke nonsecure camera streams, ACTLR and IO pools from Cliffs camera DT. */
struct uke_camera_legacy {
	const char *path;
	const char *compatible;
};

static const struct uke_camera_legacy uke_jpeg_legacy[] = {
	{ "/soc/qcom,cam-jpeg", "qcom,cam-jpeg" },
	{ "/soc/qcom,jpegenc0@ac2a000", "qcom,cam_jpeg_enc_780" },
	{ "/soc/qcom,jpegdma0@ac2b000", "qcom,cam_jpeg_dma_780" },
	{ "/soc/qcom,cam_smmu/msm_cam_smmu_jpeg", "qcom,msm-cam-smmu-cb" },
};

static const struct uke_camera_legacy uke_icp_legacy[] = {
	{ "/soc/qcom,cam-icp", "qcom,cam-icp" },
	{ "/soc/qcom,icp@ac00000", "qcom,cam-icp_v2_1" },
	{ "/soc/qcom,bps@ac2c000", "qcom,cam-bps880" },
	{ "/soc/qcom,ipe0@ac42000", "qcom,cam-ipe680" },
	{ "/soc/qcom,cam_smmu/msm_cam_smmu_icp", "qcom,msm-cam-smmu-cb" },
};

struct uke_camera_master {
	const char *compatible;
	const char *path;
	u32 sid[5];
	u32 count;
	u32 mask;
	u32 actlr;
	u64 start;
	u64 end;
	const struct uke_camera_legacy *legacy;
	unsigned int legacy_count;
	bool dma_only;
};

static const struct uke_camera_master uke_camera_masters[] = {
	{
		.compatible = "qcom,sm7675-camss",
		.path = "/soc/isp@acb6000",
		.sid = { 0x800 }, .count = 1, .mask = 0x20, .actlr = 1,
		.start = 0x100000, .end = U32_MAX,
	}, {
		.compatible = "qcom,sm7675-camss-rt-cdm",
		.path = "/soc/camera-cdm@ac25000",
		.sid = { 0x1860 }, .count = 1, .actlr = 1,
		.start = 0x100000, .end = 0xffefffff, .dma_only = true,
	}, {
		/* Encoder and JPEG DMA share a single nonsecure context. */
		.compatible = "qcom,sm7675-camss-jpeg",
		.path = "/soc/jpeg-codec@ac2a000",
		.sid = { 0x18a0 }, .count = 1, .actlr = 0x103,
		.start = 0x100000, .end = 0xffefffff, .dma_only = true,
		.legacy = uke_jpeg_legacy, .legacy_count = ARRAY_SIZE(uke_jpeg_legacy),
	}, {
		/* Only the IO region. Shared, firmware and HFI spaces are separate. */
		.compatible = "qcom,sm7675-camss-icp",
		.path = "/soc/camera-processor@ac01000",
		.sid = { 0x1820, 0x18c0, 0x1800, 0x1840, 0x1880 },
		.count = 5, .actlr = 1,
		.start = 0xf9500000, .end = 0xfffefffffULL, .dma_only = true,
		.legacy = uke_icp_legacy, .legacy_count = ARRAY_SIZE(uke_icp_legacy),
	},
};

static bool qcom_uke_rt_cdm_legacy_disabled(void)
{
	struct device_node *node;
	bool available;

	node = of_find_node_by_path("/soc/qcom,cam_smmu/msm_cam_smmu_cdm");
	available = node && of_device_is_available(node);
	of_node_put(node);
	if (available)
		return false;

	for_each_compatible_node(node, NULL, "qcom,cam-rt-cdm2_1") {
		if (of_device_is_available(node)) {
			of_node_put(node);
			return false;
		}
	}

	return true;
}

static const struct uke_camera_master *qcom_uke_camera_master(struct device *dev)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(uke_camera_masters); i++)
		if (of_device_is_compatible(dev->of_node, uke_camera_masters[i].compatible))
			return &uke_camera_masters[i];

	return NULL;
}

static bool qcom_uke_camss_device(struct device *dev)
{
	return qcom_uke_camera_master(dev) != NULL;
}

static bool qcom_uke_camera_released(const struct uke_camera_master *master)
{
	unsigned int i;

	if (!master->legacy_count)
		return !master->dma_only || qcom_uke_rt_cdm_legacy_disabled();

	for (i = 0; i < master->legacy_count; i++) {
		const struct uke_camera_legacy *old = &master->legacy[i];
		struct device_node *node = of_find_node_by_path(old->path);
		const char *status;
		bool released = node && of_device_is_compatible(node, old->compatible) &&
				!of_property_read_string(node, "status", &status) &&
				!strcmp(status, "disabled");

		of_node_put(node);
		if (!released)
			return false;
	}
	return true;
}

static bool qcom_uke_camss_actlr_matches(struct arm_smmu_device *smmu,
					struct device *dev)
{
	const struct uke_camera_master *master = qcom_uke_camera_master(dev);
	struct iommu_fwspec *spec = dev_iommu_fwspec_get(dev);
	struct device_node *node;
	const __be32 *rules;
	unsigned int i, j;
	bool found;
	int len;

	if (!master || !of_machine_is_compatible("xiaomi,uke") ||
	    !of_device_is_compatible(smmu->dev->of_node, "qcom,sm7675-boot-smmu") ||
	    !spec || spec->num_ids != master->count)
		return false;

	node = of_find_node_by_path(master->path);
	found = node && dev->of_node == node && of_device_is_available(node);
	of_node_put(node);
	if (!found)
		return false;

	rules = of_get_property(smmu->dev->of_node, "qcom,actlr", &len);
	if (!rules || len <= 0 || len % (3 * sizeof(*rules)))
		return false;

	for (j = 0; j < master->count; j++) {
		u32 expected = master->sid[j];

		if (spec->ids[j] != (FIELD_PREP(ARM_SMMU_SMR_ID, expected) |
				     FIELD_PREP(ARM_SMMU_SMR_MASK, master->mask)))
			return false;
		found = false;
		for (i = 0; i < len / sizeof(*rules); i += 3) {
			u32 sid = be32_to_cpu(rules[i]);
			u32 mask = be32_to_cpu(rules[i + 1]);

			if ((sid ^ expected) & ~(mask | master->mask))
				continue;
			if (found || sid != expected || mask != master->mask ||
			    be32_to_cpu(rules[i + 2]) != master->actlr)
				return false;
			found = true;
		}
		if (!found)
			return false;
	}
	return true;
}

static int qcom_uke_camss_init_context(struct arm_smmu_domain *domain,
				      struct io_pgtable_cfg *cfg, struct device *dev)
{
	const struct uke_camera_master *master = qcom_uke_camera_master(dev);
	struct arm_smmu_device *smmu = domain->smmu;
	unsigned int cb = domain->cfg.cbndx;

	if (!master)
		return qcom_uke_eva_init_context(domain, cfg, dev);
	if (domain->stage != ARM_SMMU_DOMAIN_S1 ||
	    cfg->ias < (master->end > U32_MAX ? 36 : 32))
		return -EOPNOTSUPP;
	if (cb >= smmu->num_context_banks || test_bit(cb, smmu->boot_context_map))
		return -EBUSY;
	if (!qcom_uke_camss_actlr_matches(smmu, dev))
		return -EINVAL;
	if (master->dma_only && !iommu_is_dma_domain(&domain->domain))
		return -EOPNOTSUPP;
	if (dev->bus_dma_limit && dev->bus_dma_limit < master->start)
		return -ERANGE;
	if (!qcom_uke_camera_released(master))
		return -EBUSY;

	arm_smmu_cb_write(smmu, cb, ARM_SMMU_CB_ACTLR, master->actlr);
	if (arm_smmu_cb_read(smmu, cb, ARM_SMMU_CB_ACTLR) != master->actlr)
		return dev_err_probe(dev, -EACCES, "CAMSS ACTLR write did not stick\n");

	/* Keep both the domain aperture and the DMA API within the fitted pool. */
	domain->domain.geometry.aperture_start = master->start;
	domain->domain.geometry.aperture_end = master->end;
	if (master->dma_only && (!dev->bus_dma_limit || dev->bus_dma_limit > master->end))
		dev->bus_dma_limit = master->end;

	return 0;
}
