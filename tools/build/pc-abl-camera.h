// SPDX-License-Identifier: GPL-2.0-only
/* PC replay only. Verify fitted resources without creating any native nodes. */
typedef uint64_t u64;
#define U32_MAX UINT32_MAX
#include "camera-profiles.h"

#define JPEG "/soc/qcom,jpegenc0@ac2a000"
#define JDMA "/soc/qcom,jpegdma0@ac2b000"
#define ICP "/soc/qcom,icp@ac00000"
#define BPS "/soc/qcom,bps@ac2c000"
#define IPE "/soc/qcom,ipe0@ac42000"
#define CONTEXT "/soc/qcom,cam_smmu/msm_cam_smmu_"
#define ICP_MAP CONTEXT "icp/iova-mem-map/"
#define ICP_RAM "/reserved-memory/camera_region@9b300000"
#define CPAS_PORT UKE_CAMSS_CPAS "/camera-bus-nodes/level3-nodes/level3-nrt"
#define AXI "/qcom,axi-port-mnoc"
#define TOP "/soc/qcom,gdsc@adf32bc"
#define BYTES(n, key, v) uke_front_bytes(fdt, n, key, v, sizeof(v))

static const struct {
	const char *path, *supply, *domain;
	u32 base, size, irq, clocks[7], nclocks;
} engines[] = {
	{ JPEG, "gdsc-supply", TOP, 0xac2a000, 0x1000, 372,
	  { CAM_CC_JPEG_CLK_SRC, CAM_CC_JPEG_CLK }, 2 },
	{ JDMA, "gdsc-supply", TOP, 0xac2b000, 0x1000, 475,
	  { CAM_CC_JPEG_CLK_SRC, CAM_CC_JPEG_CLK }, 2 },
	{ ICP, "gdsc-supply", TOP, 0xac01000, 0x1000, 463,
	  { CAM_CC_ICP_AHB_CLK, CAM_CC_ICP_CLK_SRC, CAM_CC_ICP_CLK,
	    CAM_CC_QDSS_DEBUG_XO_CLK }, 4 },
	{ BPS, "bps-vdd-supply", "/soc/qcom,gdsc@adf0004", 0xac2c000, 0xb000, 0,
	  { CAM_CC_BPS_AHB_CLK, CAM_CC_BPS_FAST_AHB_CLK, CAM_CC_BPS_CLK_SRC,
	    CAM_CC_BPS_CLK, CAM_CC_CPAS_BPS_CLK }, 5 },
	{ IPE, "ipe0-vdd-supply", "/soc/qcom,gdsc@adf0080", 0xac42000, 0x18000, 0,
	  { CAM_CC_IPE_NPS_AHB_CLK, CAM_CC_IPE_NPS_FAST_AHB_CLK,
	    CAM_CC_IPE_PPS_FAST_AHB_CLK, CAM_CC_IPE_NPS_CLK_SRC, CAM_CC_IPE_NPS_CLK,
	    CAM_CC_IPE_PPS_CLK, CAM_CC_CPAS_IPE_NPS_CLK }, 7 },
};

static bool camera_engines(const void *fdt)
{
	int soc = fdt_path_offset(fdt, "/soc");
	u32 cc = uke_camss_provider(fdt, "/soc/clock-controller@ade0000",
				    "qcom,sm7675-camcc", "#clock-cells", 1);
	u32 gic = uke_camss_provider(fdt, "/soc/interrupt-controller@17100000",
				     "arm,gic-v3", "#interrupt-cells", 3);

	if (!cc || !gic || !uke_front_u32(fdt, soc, "#address-cells", 1) ||
	    !uke_front_u32(fdt, soc, "#size-cells", 1))
		return false;
	for (unsigned i = 0; i < ARRAY_SIZE(engines); i++) {
		const typeof(*engines) *e = &engines[i];
		int node = fdt_path_offset(fdt, e->path);
		int rail = fdt_path_offset(fdt, e->domain);
		u32 supply = fdt_get_phandle(fdt, rail);
		bool jpeg = e->base == 0xac2a000 || e->base == 0xac2b000;
		fdt32_t regs[] = { cpu_to_fdt32(e->base), cpu_to_fdt32(e->size),
			cpu_to_fdt32(jpeg ? 0xac19000 : 0xac04000),
			cpu_to_fdt32(jpeg ? 0xac80 : 0x1000) };
		fdt32_t irq[] = { cpu_to_fdt32(GIC_SPI), cpu_to_fdt32(e->irq),
				   cpu_to_fdt32(IRQ_TYPE_EDGE_RISING) };
		fdt32_t clocks[14];

		for (unsigned j = 0; j < e->nclocks; j++) {
			clocks[2 * j] = cpu_to_fdt32(cc);
			clocks[2 * j + 1] = cpu_to_fdt32(e->clocks[j]);
		}
		/* The second JPEG tuple describes shared CAMNOC, not another engine. */
		if (!supply || !uke_front_disabled(fdt, rail) ||
		    fdt_node_check_compatible(fdt, rail, "qcom,gdsc") ||
		    !uke_front_u32(fdt, node, e->supply, supply) ||
		    !uke_front_disabled(fdt, node) ||
		    !uke_front_u32(fdt, node, "cell-index", 0) ||
		    !uke_front_bytes(fdt, node, "reg", regs, e->irq ? 16 : 8) ||
		    !uke_camss_mmio_free(fdt, soc, regs, !jpeg && e->irq ? 4 : 2) ||
		    !uke_front_bytes(fdt, node, "clocks", clocks, e->nclocks * 8) ||
		    fdt_getprop(fdt, node, "interrupts-extended", NULL))
			return false;
		if (e->irq) {
			if (uke_camss_inherited_irq(fdt, node) != gic || !BYTES(node, "interrupts", irq))
				return false;
		} else if (fdt_getprop(fdt, node, "interrupts", NULL)) {
			return false;
		}
	}
	return true;
}

static bool camera_isp_memory(const void *fdt)
{
	int node = fdt_path_offset(fdt, ICP);
	int ram = fdt_path_offset(fdt, ICP_RAM);
	u32 ph = fdt_get_phandle(fdt, ram);
	fdt32_t reg[] = { 0, cpu_to_fdt32(0x9b300000), 0, cpu_to_fdt32(0x800000) };
	static const struct { const char *path; u32 start, size; } areas[] = {
		{ ICP_MAP "iova-mem-qdss-region", 0xc0000000, 0x100000 },
		{ ICP_MAP "iova-mem-device-region", 0xc0100000, 0x100000 },
		{ ICP_MAP "iova-mem-region-fwuncached-region", 0xc0200000, 0x500000 },
		{ ICP_MAP "iova-mem-region-fwuncached-region/iova-mem-region-generic-region",
		  0xc0300000, 0x200000 },
		{ ICP_MAP "iova-mem-region-fwuncached-region/iova-mem-region-global-sync-region",
		  0xc0200000, 0x100000 },
		{ ICP_MAP "iova-mem-region-shared", 0xc0700000, 0x38e00000 },
	};

	if (!ph || !uke_camss_available(fdt, ram) || !BYTES(ram, "reg", reg) ||
	    !uke_front_bytes(fdt, ram, "no-map", "", 0) ||
	    fdt_getprop(fdt, ram, "reusable", NULL) ||
	    !uke_front_u32(fdt, node, "memory-region", ph) ||
	    !uke_front_u32(fdt, node, "icp-version", 0x201) ||
	    !BYTES(node, "fw_name", "CAMERA_ICP"))
		return false;
	for (unsigned i = 0; i < ARRAY_SIZE(areas); i++) {
		int id = fdt_path_offset(fdt, areas[i].path);
		fdt32_t start[] = { 0, cpu_to_fdt32(areas[i].start) };
		fdt32_t size[] = { 0, cpu_to_fdt32(areas[i].size) };

		if (!uke_camss_available(fdt, id) || !BYTES(id, "iova-region-start", start) ||
		    !BYTES(id, "iova-region-len", size))
			return false;
	}
	return true;
}

static bool camera_context(const void *fdt, const struct uke_camera_master *m, bool jpeg)
{
	u64 len = m->end - m->start + 1;
	fdt32_t pool[] = { cpu_to_fdt32(m->start >> 32), cpu_to_fdt32(m->start),
			    cpu_to_fdt32(len >> 32), cpu_to_fdt32(len) };
	int cb = fdt_path_offset(fdt, jpeg ? CONTEXT "jpeg" : CONTEXT "icp");
	int map = fdt_subnode_offset(fdt, cb, "iova-mem-map");
	int io = fdt_subnode_offset(fdt, map, "iova-mem-region-io");
	u32 smmu = uke_camss_provider(fdt, "/soc/apps-smmu@15000000",
				       "qcom,sm7675-boot-smmu", "#iommu-cells", 2);
	int n, bytes;
	const fdt32_t *rules, *ids;

	if (!smmu || !m->dma_only || m->mask || m->count != (jpeg ? 1 : 5) ||
	    m->legacy_count != (jpeg ? 4 : 5) ||
	    fdt_path_offset(fdt, m->path) != -FDT_ERR_NOTFOUND ||
	    !uke_front_bytes(fdt, cb, "dma-coherent", "", 0) ||
	    !BYTES(cb, "qcom,iommu-dma-addr-pool", pool) ||
	    !uke_camss_available(fdt, io) || !uke_front_u32(fdt, io, "iova-region-id", 3) ||
	    !BYTES(io, "iova-region-name", "io") ||
	    !uke_front_bytes(fdt, io, "iova-region-start", pool, 8) ||
	    !uke_front_bytes(fdt, io, "iova-region-len", pool + 2, 8))
		return false;
	/* The two original managers still exist. No native handoff yet. */
	for (unsigned i = 0; i < m->legacy_count; i++) {
		int node = fdt_path_offset(fdt, m->legacy[i].path);

		if (fdt_node_check_compatible(fdt, node, m->legacy[i].compatible) ||
		    (i ? !uke_front_disabled(fdt, node) : !BYTES(node, "status", "ok")))
			return false;
	}
	rules = fdt_getprop(fdt, fdt_node_offset_by_phandle(fdt, smmu), "qcom,actlr", &n);
	ids = fdt_getprop(fdt, cb, "iommus", &bytes);
	if (!rules || n <= 0 || n % 12 || !ids || bytes != m->count * 12)
		return false;
	for (unsigned i = 0; i < m->count; i++) {
		unsigned found = 0;

		if (fdt32_to_cpu(ids[i * 3]) != smmu || fdt32_to_cpu(ids[i * 3 + 1]) != m->sid[i] ||
		    ids[i * 3 + 2] || !uke_camss_sid_unclaimed(fdt, smmu, m->sid[i], 0))
			return false;
		for (int j = 0; j < n / 4; j += 3) {
			u32 sid = fdt32_to_cpu(rules[j]), mask = fdt32_to_cpu(rules[j + 1]);

			if ((sid ^ m->sid[i]) & ~mask)
				continue;
			if (mask || fdt32_to_cpu(rules[j + 2]) != m->actlr)
				return false;
			found++;
		}
		if (found != 1)
			return false;
	}
	return true;
}

static bool camera_paths(const void *fdt)
{
	u32 mm = uke_camss_provider(fdt, "/soc/interconnect@1400000",
				    "qcom,cliffs-mmss_noc", "#interconnect-cells", 1);
	u32 mc = uke_camss_provider(fdt, "/soc/interconnect@1",
				    "qcom,cliffs-mc_virt", "#interconnect-cells", 2);
	int jpeg = fdt_path_offset(fdt, "/soc/qcom,cam-jpeg");
	int icp = fdt_path_offset(fdt, "/soc/qcom,cam-icp");
	int port0 = fdt_path_offset(fdt, CPAS_PORT "0-rd-wr-sum" AXI);
	int port1 = fdt_path_offset(fdt, CPAS_PORT "1-rd-wr-sum" AXI);
	fdt32_t bus[] = { cpu_to_fdt32(mm), cpu_to_fdt32(13), cpu_to_fdt32(mc),
			  cpu_to_fdt32(512), 0 };

	if (!mm || !mc || !uke_front_disabled(fdt, fdt_path_offset(fdt, UKE_CAMSS_CPAS)) ||
	    !BYTES(port0, "interconnects", bus) ||
	    !BYTES(jpeg, "compat-hw-name", "qcom,jpegenc0\0qcom,jpegdma0") ||
	    !BYTES(icp, "compat-hw-name", "qcom,icp\0qcom,ipe0\0qcom,bps") ||
	    !uke_front_u32(fdt, jpeg, "num-jpeg-enc", 1) ||
	    !uke_front_u32(fdt, jpeg, "num-jpeg-dma", 1) ||
	    !uke_front_u32(fdt, icp, "num-icp", 1) ||
	    !uke_front_u32(fdt, icp, "num-ipe", 1) ||
	    !uke_front_u32(fdt, icp, "num-bps", 1))
		return false;
	bus[1] = cpu_to_fdt32(12);
	return BYTES(port1, "interconnects", bus);
}

static const char *camera_check(const void *fdt)
{
	bool jpeg = false, icp = false;

	if (!camera_engines(fdt))
		return "camera engine resources";
	if (!camera_isp_memory(fdt))
		return "ICP firmware or IO reservations";
	if (!camera_paths(fdt))
		return "camera CPAS or managers";
	for (unsigned i = 0; i < ARRAY_SIZE(uke_camera_masters); i++) {
		const struct uke_camera_master *m = &uke_camera_masters[i];

		if (!strcmp(m->compatible, "qcom,sm7675-camss-jpeg")) {
			if (jpeg || !camera_context(fdt, m, true))
				return "JPEG context";
			jpeg = true;
		}
		if (!strcmp(m->compatible, "qcom,sm7675-camss-icp")) {
			if (icp || !camera_context(fdt, m, false))
				return "ICP context";
			icp = true;
		}
	}
	return jpeg && icp ? NULL : "missing camera profile";
}

/* Change one property at a time on a new scratch copy, never on the input. */
static void check_camera_resources(const void *fdt)
{
	static const struct { const char *path, *key; } changes[] = {
		{ JPEG, "interrupts" }, { JDMA, "interrupts" }, { ICP, "interrupts" },
		{ JPEG, "gdsc-supply" }, { BPS, "bps-vdd-supply" }, { IPE, "ipe0-vdd-supply" },
		{ ICP, "memory-region" }, { ICP_RAM, "reg" }, { ICP_RAM, "no-map" },
		{ ICP, "fw_name" }, { ICP, "icp-version" },
		{ ICP_MAP "iova-mem-region-shared", "iova-region-len" },
		{ ICP_MAP "iova-mem-region-fwuncached-region", "iova-region-start" },
		{ ICP_MAP "iova-mem-region-io", "iova-region-len" },
		{ CONTEXT "jpeg", "qcom,iommu-dma-addr-pool" },
		{ CONTEXT "icp", "qcom,iommu-dma-addr-pool" },
		{ CONTEXT "jpeg", "iommus" }, { CONTEXT "icp", "iommus" },
		{ CONTEXT "jpeg", "dma-coherent" }, { CONTEXT "icp", "status" },
		{ "/soc/qcom,cam-jpeg", "compat-hw-name" }, { "/soc/qcom,cam-icp", "num-bps" },
		{ CPAS_PORT "0-rd-wr-sum" AXI, "interconnects" },
		{ CPAS_PORT "1-rd-wr-sum" AXI, "interconnects" },
	};
	const char *error = camera_check(fdt);
	unsigned tests = 0;

	require(!error, error);
	for (unsigned i = 0; i < ARRAY_SIZE(changes); i++) {
		int bytes;
		const char *key = changes[i].key;
		memcpy(input, fdt, fdt_totalsize(fdt));
		int node = fdt_path_offset(input, changes[i].path);
		unsigned char *v = fdt_getprop_w(input, node, key, &bytes);

		require(v != NULL, key);
		if (bytes)
			v[bytes - 1] ^= 1;
		else
			require(!fdt_delprop(input, node, key), key);
		require(camera_check(input) != NULL, key);
		tests++;
	}
	for (unsigned i = 0; i < ARRAY_SIZE(engines); i++) {
		const typeof(*engines) *e = &engines[i];
		fdt32_t alias[] = { cpu_to_fdt32(e->base + e->size - 1), cpu_to_fdt32(2) };

		for (unsigned j = 0; j < e->nclocks; j++) {
			memcpy(input, fdt, fdt_totalsize(fdt));
			int node = fdt_path_offset(input, e->path);
			fdt32_t *v = fdt_getprop_w(input, node, "clocks", NULL);

			v[2 * j + 1] ^= cpu_to_fdt32(1);
			require(!camera_engines(input), "wrong camera clock");
			tests++;
		}
		require(!fdt_open_into(fdt, input, sizeof(input)), "copy for MMIO test");
		int node = fdt_add_subnode(input, fdt_path_offset(input, "/soc"), "test-owner");
		require(node >= 0 && !fdt_setprop(input, node, "reg", alias, sizeof(alias)),
			"camera MMIO alias");
		require(!camera_engines(input), "overlapping camera MMIO");
		tests++;
	}
	u32 smmu = uke_front_phandle(fdt, "/soc/apps-smmu@15000000");
	for (unsigned i = 0; i < ARRAY_SIZE(uke_camera_masters); i++) {
		const struct uke_camera_master *m = &uke_camera_masters[i];

		if (!m->legacy_count)
			continue;
		for (unsigned j = 0; j < m->count; j++) {
			fdt32_t stream[] = { cpu_to_fdt32(smmu), cpu_to_fdt32(m->sid[j]), 0 };
			fdt32_t broad[] = { cpu_to_fdt32(m->sid[j] & ~0x20),
					    cpu_to_fdt32(0x20), cpu_to_fdt32(m->actlr) };
			require(!fdt_open_into(fdt, input, sizeof(input)), "copy for SID test");
			int node = fdt_add_subnode(input, fdt_path_offset(input, "/soc"), "test-owner");
			require(node >= 0 && !fdt_setprop(input, node, "iommus", stream, sizeof(stream)),
				"camera SID alias");
			require(camera_check(input) != NULL, "claimed camera SID");
			require(!fdt_open_into(fdt, input, sizeof(input)), "copy for ACTLR test");
			node = fdt_node_offset_by_phandle(input, smmu);
			require(!fdt_appendprop(input, node, "qcom,actlr", broad, sizeof(broad)),
				"insert ambiguous ACTLR rule");
			require(camera_check(input) != NULL, "overlapping camera rule");
			tests += 2;
		}
	}
	fprintf(stderr, "Camera resources: 5 disabled engines, 2 contexts, %u rejections\n", tests);
}
#undef BYTES
