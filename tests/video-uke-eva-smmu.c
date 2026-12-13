/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint32_t __be32;
#define ARM_SMMU_CB_ACTLR 4
#define ARM_SMMU_DOMAIN_S1 1
#define ARM_SMMU_SMR_ID 0xffff
#define IO_PGTABLE_QUIRK_ARM_TTBR1 1
#define FIELD_GET(mask, value) ((value) & (mask))
#define min_not_zero(left, right) ((left) && (left) < (right) ? (left) : (right))
#define dev_err_probe(dev, err, ...) (err)

struct iommu_fwspec { unsigned int num_ids; u32 ids[2]; };
struct device { const char *of_node; struct iommu_fwspec *spec; };
struct iommu_domain {
	struct {
		unsigned long aperture_start, aperture_end;
		bool force_aperture;
	} geometry;
};
struct arm_smmu_device {
	struct device *dev;
	unsigned long context_map[1], boot_context_map[1];
	unsigned int num_context_banks;
};
struct arm_smmu_domain {
	struct iommu_domain domain;
	struct arm_smmu_device *smmu;
	unsigned int stage;
	struct { unsigned int cbndx; } cfg;
};
struct io_pgtable_cfg { unsigned int ias, quirks; };
static bool machine, stuck;
static unsigned int allocations, writes, fallbacks;
static u32 reg, rules[12];
static int rule_bytes;

static struct iommu_fwspec *dev_iommu_fwspec_get(struct device *dev) { return dev->spec; }
static bool of_machine_is_compatible(const char *name)
{
	assert(!strcmp(name, "xiaomi,uke"));
	return machine;
}
static bool of_device_is_compatible(const char *node, const char *name)
{
	return !strcmp(node, name);
}
static const void *of_get_property(const char *node, const char *name, int *size)
{
	(void)node;
	assert(!strcmp(name, "qcom,actlr"));
	*size = rule_bytes;
	return rule_bytes ? rules : NULL;
}
static u32 be32_to_cpu(u32 value) { return __builtin_bswap32(value); }
static bool test_bit(unsigned int bit, const unsigned long *bank) { return *bank & (1UL << bit); }
static int __arm_smmu_alloc_bitmap(unsigned long *map, int start, unsigned int count)
{
	assert(!*map && start == 2 && count == 16);
	allocations++;
	return 3;
}

static int qcom_uke_cdsp_init_context(struct arm_smmu_domain *d, struct io_pgtable_cfg *c,
				      struct device *dev)
{
	fallbacks++;
	return 17;
}
static bool qcom_uke_cdsp_domain(struct arm_smmu_device *s, struct device *d) { return false; }
static bool qcom_uke_cdsp_actlr_matches(struct arm_smmu_device *s, struct device *d) { return false; }
static bool qcom_uke_video_domain(struct arm_smmu_device *s, struct device *d) { return false; }
static bool qcom_uke_video_actlr_matches(struct arm_smmu_device *s) { return false; }
static bool qcom_uke_display_domain(struct arm_smmu_device *s, struct device *d) { return false; }
static bool qcom_uke_display_actlr_matches(struct arm_smmu_device *s) { return false; }
static bool qcom_uke_sensor_cb(struct device *dev) { return false; }
static bool qcom_uke_hdmi_dma(struct device *dev) { return false; }
static bool qcom_uke_audio_config_dma(struct device *dev, struct arm_smmu_device *s) { return false; }

static void arm_smmu_cb_write(struct arm_smmu_device *s, unsigned int cb, unsigned int off, u32 val)
{
	assert(cb == 3 && off == ARM_SMMU_CB_ACTLR && val == 0x103);
	writes++;
	if (!stuck)
		reg = val;
}
static u32 arm_smmu_cb_read(struct arm_smmu_device *s, unsigned int cb, unsigned int off)
{
	assert(cb == 3 && off == ARM_SMMU_CB_ACTLR);
	return reg;
}

#include "uke-eva-smmu.c"
#include "actual-allocation.inc"

static void finalize_window(struct iommu_domain *domain, struct io_pgtable_cfg pgtbl_cfg)
{
	unsigned int ias = pgtbl_cfg.ias;
#include "actual-window.inc"
}

static struct iommu_fwspec spec;
static struct device supplier, eva;
static struct arm_smmu_device smmu;
static struct arm_smmu_domain domain;
static struct io_pgtable_cfg cfg;

static void add_rule(unsigned int n, u32 sid, u32 mask, u32 value)
{
	rules[n * 3] = __builtin_bswap32(sid);
	rules[n * 3 + 1] = __builtin_bswap32(mask);
	rules[n * 3 + 2] = __builtin_bswap32(value);
	if (rule_bytes < (n + 1) * 3 * sizeof(u32))
		rule_bytes = (n + 1) * 3 * sizeof(u32);
}

static void reset(void)
{
	spec = (struct iommu_fwspec){ 1, { 0x1920 } };
	supplier = (struct device){ "qcom,sm7675-boot-smmu", NULL };
	eva = (struct device){ "qcom,sm7675-eva", &spec };
	smmu = (struct arm_smmu_device){ .dev = &supplier, .num_context_banks = 16 };
	domain = (struct arm_smmu_domain){ .smmu = &smmu, .stage = ARM_SMMU_DOMAIN_S1,
					  .cfg = { 3 } };
	cfg = (struct io_pgtable_cfg){ 36, 0 };
	machine = true;
	stuck = false;
	allocations = writes = fallbacks = reg = rule_bytes = 0;
	add_rule(0, 0x1920, 0, 0x103);
	add_rule(1, 0x1940, 0, 0x103);
}

static int allocate(void) { return qcom_uke_smmu_alloc_context_bank(&domain, &smmu, &eva, 2); }
static int init(void) { return qcom_uke_eva_init_context(&domain, &cfg, &eva); }

int main(void)
{
	reset();
	assert(allocate() == 3 && allocations == 1 && !writes);
	assert(init() == 0 && writes == 1);
	finalize_window(&domain.domain, cfg);
	assert(domain.domain.geometry.aperture_start == 0x4b000000UL);
	assert(domain.domain.geometry.aperture_end == 0xdaffffffUL);
	assert(domain.domain.geometry.force_aperture);

	reset(); add_rule(2, 0x1920, 0, 0x103);
	assert(allocate() == -EINVAL && init() == -EINVAL && !writes);
	reset(); add_rule(2, 0x1921, 1, 0x103);
	assert(allocate() == -EINVAL && !allocations);
	reset(); add_rule(0, 0x1920, 0, 0x303);
	assert(allocate() == -EINVAL && !allocations);
	reset(); rule_bytes--;
	assert(allocate() == -EINVAL && !allocations);
	reset(); spec.ids[0] = 0x40;
	assert(allocate() == -EINVAL && !allocations);
	reset(); spec.ids[0] = 0x1923;
	assert(allocate() == -EINVAL && !allocations);
	reset(); spec.num_ids = 2;
	assert(allocate() == -EINVAL && !allocations);
	reset(); machine = false;
	assert(allocate() == -EINVAL && init() == -EINVAL && !writes);
	reset(); supplier.of_node = "qcom,sm7675-usb-smmu";
	assert(allocate() == -EINVAL && !allocations);
	reset(); domain.stage = 2;
	assert(init() == -EOPNOTSUPP && !writes);
	reset(); cfg.ias = 31;
	assert(init() == -EOPNOTSUPP && !writes);
	reset(); smmu.boot_context_map[0] = 1UL << 3;
	assert(init() == -EBUSY && !writes);
	reset(); domain.cfg.cbndx = 16;
	assert(init() == -EBUSY && !writes);
	reset(); stuck = true;
	assert(init() == -EACCES && writes == 1 && !domain.domain.geometry.aperture_end);

	reset(); eva.of_node = "legacy-usb"; spec.ids[0] = 0x40;
	assert(allocate() == 3 && init() == 17 && fallbacks == 1 && !writes);
	finalize_window(&domain.domain, cfg);
	assert(domain.domain.geometry.aperture_end == (1UL << cfg.ias) - 1);
	cfg.quirks = IO_PGTABLE_QUIRK_ARM_TTBR1;
	finalize_window(&domain.domain, cfg);
	assert(domain.domain.geometry.aperture_end == ~0UL);
	assert(domain.domain.geometry.aperture_start == ~0UL << cfg.ias);
	puts("Uke EVA SMMU: exact stream, fresh ACTLR bank, bounded IOVA and legacy delegation passed.");
}
