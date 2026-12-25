/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) 2023-2024, Qualcomm Innovation Center, Inc. All rights reserved.
 * Primary-display HLOS routes adapted from Xiaomi cliffs.c to Linux 7.2.10.
 * OEM commit: 5712080a4b0c0b1a879e6d145c601c649ddaddfd.
 * Included in the isolated native-display qnoc-cliffs-usb.c.
 * Reuses the existing LLCC/DDR and configuration nodes, not parallel providers.
 * Reuses HLOS camera HF with the existing shared memory route; no voter aliases.
 */
#define MASTER_CAMNOC_HF 11
#define MASTER_CAMNOC_SF 13
#define MASTER_MDP 21
#define MASTER_MNOC_HF_MEM_NOC 23
#define SLAVE_DISPLAY_CFG 524
#define SLAVE_MNOC_HF_MEM_NOC 559
#define MASTER_MNOC_SF_MEM_NOC 24
#define MASTER_VIDEO 28
#define MASTER_VIDEO_PROC 30
#define SLAVE_VENUS_CFG 548
#define SLAVE_MNOC_SF_MEM_NOC 560

static struct qcom_icc_node qns_mem_noc_hf;
static struct qcom_icc_node qnm_mnoc_hf;
static struct qcom_icc_node qnm_mnoc_sf;
static struct qcom_icc_node qns_mem_noc_sf;

/* Exact Uke OEM HLOS camera route; source 5712080a cliffs.c. */
static const struct qcom_icc_qosbox qnm_camnoc_hf_qos = {
	.num_ports = 2,
	.port_offsets = { 0xa8000, 0xa9000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_camnoc_hf = {
	.name = "qnm_camnoc_hf",
	.channels = 2,
	.buswidth = 32,
	.qosbox = &qnm_camnoc_hf_qos,
	.num_links = 1,
	.link_nodes = { &qns_mem_noc_hf },
};

/* The fitted RT CDM command reads use the HLOS CAMNOC SF master. */
static const struct qcom_icc_qosbox qnm_camnoc_sf_qos = {
	.num_ports = 2,
	.port_offsets = { 0x2b000, 0x2c000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_camnoc_sf = {
	.name = "qnm_camnoc_sf",
	.channels = 2,
	.buswidth = 32,
	.qosbox = &qnm_camnoc_sf_qos,
	.num_links = 1,
	.link_nodes = { &qns_mem_noc_sf },
};

/* Exact Uke OEM video route and QoS, using only the existing HLOS voters. */
static const struct qcom_icc_qosbox qnm_video_qos = {
	.num_ports = 1,
	.port_offsets = { 0x30000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_video = {
	.name = "qnm_video",
	.channels = 1,
	.buswidth = 32,
	.qosbox = &qnm_video_qos,
	.num_links = 1,
	.link_nodes = { &qns_mem_noc_sf },
};

/* Cliffs EVA is a separate HLOS master on the shared SF memory route. */
static const struct qcom_icc_qosbox qnm_video_cvp_qos = {
	.num_ports = 1,
	.port_offsets = { 0x33000 },
	.prio = 3,
	.urg_fwd = 0,
	.prio_fwd_disable = 1,
};

static struct qcom_icc_node qnm_video_cvp = {
	.name = "qnm_video_cvp",
	.channels = 1,
	.buswidth = 32,
	.qosbox = &qnm_video_cvp_qos,
	.num_links = 1,
	.link_nodes = { &qns_mem_noc_sf },
};

static struct qcom_icc_node qns_mem_noc_sf = {
	.name = "qns_mem_noc_sf",
	.channels = 2,
	.buswidth = 32,
	.num_links = 1,
	.link_nodes = { &qnm_mnoc_sf },
};

static const struct qcom_icc_qosbox qnm_mnoc_sf_qos = {
	.num_ports = 2,
	.port_offsets = { 0x35000, 0x75000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_mnoc_sf = {
	.name = "qnm_mnoc_sf",
	.channels = 2,
	.buswidth = 32,
	.qosbox = &qnm_mnoc_sf_qos,
	.num_links = 2,
	.link_nodes = { &qns_gem_noc_cnoc, &qns_llcc },
};

static struct qcom_icc_node qhs_venus_cfg = {
	.name = "qhs_venus_cfg",
	.channels = 1,
	.buswidth = 4,
};

static struct qcom_icc_bcm bcm_mm1 = {
	.name = "MM1",
	.enable_mask = 0x1,
	.num_nodes = 4,
	.nodes = { &qns_mem_noc_sf, &qnm_camnoc_hf, &qnm_video_cvp, &qnm_camnoc_sf },
};

static const struct qcom_icc_qosbox qnm_mdp_qos = {
	.num_ports = 2,
	.port_offsets = { 0xad000, 0xae000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_mdp = {
	.name = "qnm_mdp",
	.channels = 2,
	.buswidth = 32,
	.qosbox = &qnm_mdp_qos,
	.num_links = 1,
	.link_nodes = { &qns_mem_noc_hf },
};

static struct qcom_icc_node qns_mem_noc_hf = {
	.name = "qns_mem_noc_hf",
	.channels = 2,
	.buswidth = 32,
	.num_links = 1,
	.link_nodes = { &qnm_mnoc_hf },
};

static const struct qcom_icc_qosbox qnm_mnoc_hf_qos = {
	.num_ports = 2,
	.port_offsets = { 0x33000, 0x73000 },
	.prio = 0,
	.urg_fwd = 1,
	.prio_fwd_disable = 0,
};

static struct qcom_icc_node qnm_mnoc_hf = {
	.name = "qnm_mnoc_hf",
	.channels = 2,
	.buswidth = 32,
	.qosbox = &qnm_mnoc_hf_qos,
	.num_links = 2,
	.link_nodes = { &qns_gem_noc_cnoc, &qns_llcc },
};

static struct qcom_icc_node qhs_display_cfg = {
	.name = "qhs_display_cfg",
	.channels = 1,
	.buswidth = 4,
	.num_links = 0,
};

/*
 * Preserve the BCM voter's minimum active/wake vote across O82 runtime
 * blanking. Withdrawing the last active vote can leave the next MDSS wake
 * batch waiting for MM0. The sleep bucket and requested bandwidth still
 * follow the regular ICC aggregation.
 */
static struct qcom_icc_bcm bcm_mm0 = {
	.name = "MM0",
	.keepalive = true,
	.num_nodes = 1,
	.nodes = { &qns_mem_noc_hf },
};

static struct qcom_icc_node * const mmss_noc_nodes[] = {
	[MASTER_CAMNOC_HF] = &qnm_camnoc_hf,
	[MASTER_CAMNOC_SF] = &qnm_camnoc_sf,
	[MASTER_VIDEO] = &qnm_video,
	[MASTER_VIDEO_PROC] = &qnm_video_cvp,
	[SLAVE_MNOC_SF_MEM_NOC] = &qns_mem_noc_sf,
	[MASTER_MDP] = &qnm_mdp,
	[SLAVE_MNOC_HF_MEM_NOC] = &qns_mem_noc_hf,
};

static struct qcom_icc_bcm * const mmss_noc_bcms[] = {
	&bcm_mm1,
	&bcm_mm0,
};

static const struct qcom_icc_desc cliffs_mmss_noc = {
	.config = &cliffs_icc_regmap_config,
	.nodes = mmss_noc_nodes,
	.num_nodes = ARRAY_SIZE(mmss_noc_nodes),
	.bcms = mmss_noc_bcms,
	.num_bcms = ARRAY_SIZE(mmss_noc_bcms),
	.qos_required = true,
};

/* Integration must add qnm_mnoc_hf to gem_noc_nodes and bcm_sh1;
 * add qhs_display_cfg to cnoc_cfg_nodes, qsm_cfg.links and bcm_cn1;
 * and register cliffs_mmss_noc on the existing stock mmss_noc provider.
 * These declarations alone intentionally do not register another provider.
 */
