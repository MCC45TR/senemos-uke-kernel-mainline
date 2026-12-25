/* SPDX-License-Identifier: GPL-2.0-only */
/* Included by the Uke implementation of arm-smmu-qcom.c. */

#define UKE_EVA_SID 0x1920
#define UKE_EVA_ACTLR 0x103
#define UKE_EVA_IOVA_START 0x4b000000UL
#define UKE_EVA_IOVA_END 0xdaffffffUL

static bool qcom_uke_eva_device(struct device *dev)
{
	return of_device_is_compatible(dev->of_node, "qcom,sm7675-eva");
}

static bool qcom_uke_eva_actlr_matches(struct arm_smmu_device *smmu,
				      struct device *dev)
{
	struct iommu_fwspec *spec = dev_iommu_fwspec_get(dev);
	const __be32 *rules;
	int len, i;
	bool found = false;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_device_is_compatible(smmu->dev->of_node, "qcom,sm7675-boot-smmu") ||
	    !spec || spec->num_ids != 1 || spec->ids[0] != UKE_EVA_SID)
		return false;

	rules = of_get_property(smmu->dev->of_node, "qcom,actlr", &len);
	if (!rules || len <= 0 || len % (3 * sizeof(u32)))
		return false;
	for (i = 0; i < len / sizeof(u32); i += 3) {
		u32 sid = be32_to_cpu(rules[i]);
		u32 mask = be32_to_cpu(rules[i + 1]);
		u32 actlr = be32_to_cpu(rules[i + 2]);

		if ((sid ^ UKE_EVA_SID) & ~mask)
			continue;
		if (found || sid != UKE_EVA_SID || mask || actlr != UKE_EVA_ACTLR)
			return false;
		found = true;
	}

	return found;
}

static int qcom_uke_eva_init_context(struct arm_smmu_domain *domain,
				    struct io_pgtable_cfg *cfg, struct device *dev)
{
	struct arm_smmu_device *smmu = domain->smmu;
	unsigned int cb = domain->cfg.cbndx;

	if (!qcom_uke_eva_device(dev))
		return qcom_uke_cdsp_init_context(domain, cfg, dev);
	if (domain->stage != ARM_SMMU_DOMAIN_S1 || cfg->ias < 32)
		return -EOPNOTSUPP;
	if (cb >= smmu->num_context_banks || test_bit(cb, smmu->boot_context_map))
		return -EBUSY;
	if (!qcom_uke_eva_actlr_matches(smmu, dev))
		return -EINVAL;

	arm_smmu_cb_write(smmu, cb, ARM_SMMU_CB_ACTLR, UKE_EVA_ACTLR);
	if (arm_smmu_cb_read(smmu, cb, ARM_SMMU_CB_ACTLR) != UKE_EVA_ACTLR)
		return dev_err_probe(dev, -EACCES, "EVA ACTLR write did not stick\n");

	/* Fitted nonsecure DMA pool, inclusive of the final IOVA. */
	domain->domain.geometry.aperture_start = UKE_EVA_IOVA_START;
	domain->domain.geometry.aperture_end = UKE_EVA_IOVA_END;
	return 0;
}
