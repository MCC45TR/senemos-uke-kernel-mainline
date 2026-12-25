/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#ifndef __IRIS_CORE_H__
#define __IRIS_CORE_H__

#include <linux/types.h>
#include <linux/dma-mapping.h>
#include <linux/pm_domain.h>
#include <media/v4l2-device.h>

#include "iris_hfi_common.h"
#include "iris_hfi_queue.h"
#include "iris_platform_common.h"
#include "iris_resources.h"
#include "iris_state.h"

struct icc_info {
	const char		*name;
	u32			bw_min_kbps;
	u32			bw_max_kbps;
};

#define IRIS_FW_VERSION_LENGTH		128
#define IFACEQ_CORE_PKT_SIZE		(1024 * 4)

#define IRIS_NP_RESERVE_IOVA_START	0x0
#define IRIS_NP_RESERVE_IOVA_SIZE	0x25800000

enum domain_type {
	ENCODER	= BIT(0),
	DECODER	= BIT(1),
};

struct qcom_ubwc_cfg_data;

/* Core lifetime counts only. No payloads, addresses, or session identifiers. */
enum iris_uke_counter {
	UKE_HFI_CMD_OPEN,
	UKE_HFI_CMD_CLOSE,
	UKE_HFI_CMD_START,
	UKE_HFI_CMD_STOP,
	UKE_HFI_CMD_DRAIN,
	UKE_HFI_CMD_RESUME,
	UKE_HFI_CMD_BUFFER,
	UKE_HFI_CMD_DELIVERY_MODE,
	UKE_HFI_CMD_SUBSCRIBE_MODE,
	UKE_HFI_CMD_SETTINGS_CHANGE,
	UKE_HFI_CMD_PAUSE,
	UKE_HFI_PROP_QUALITY_MODE,
	UKE_HFI_PROP_STAGE,
	UKE_HFI_PROP_PIPE,
	UKE_HFI_PROP_FRAME_RATE,
	UKE_HFI_PROP_PROFILE,
	UKE_HFI_PROP_LEVEL,
	UKE_HFI_PROP_TIER,
	UKE_HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT,
	UKE_HFI_PROP_PICTURE_TYPE,
	UKE_HFI_PROP_NO_OUTPUT,
	UKE_HFI_PROP_BITSTREAM_RESOLUTION,
	UKE_HFI_PROP_CROP_OFFSETS,
	UKE_HFI_PROP_LUMA_CHROMA_BIT_DEPTH,
	UKE_HFI_PROP_CODED_FRAMES,
	UKE_HFI_PROP_PIC_ORDER_CNT_TYPE,
	UKE_HFI_PROP_SIGNAL_COLOR_INFO,
	UKE_HFI_OTHER_PROPERTY,
	UKE_HFI_OTHER_COMMAND,
	UKE_HFI_INFORMATION,
	UKE_HFI_SESSION_ERROR,
	UKE_HFI_COUNTERS,
};

/**
 * struct iris_core - holds core parameters valid for all instances
 *
 * @dev: reference to device structure
 * @reg_base: IO memory base address
 * @irq: iris irq
 * @v4l2_dev: a holder for v4l2 device structure
 * @vdev_dec: iris video device structure for decoder
 * @vdev_enc: iris video device structure for encoder
 * @iris_v4l2_file_ops: iris v4l2 file ops
 * @iris_v4l2_ioctl_ops_dec: iris v4l2 ioctl ops for decoder
 * @iris_v4l2_ioctl_ops_enc: iris v4l2 ioctl ops for encoder
 * @iris_vb2_ops: iris vb2 ops
 * @icc_tbl: table of iris interconnects
 * @icc_count: count of iris interconnects
 * @pmdomain_tbl: table of iris power domains
 * @opp_pmdomain_tbl: table of opp power domains
 * @clock_tbl: table of iris clocks
 * @clk_count: count of iris clocks
 * @resets: table of iris reset clocks
 * @controller_resets: table of controller reset clocks
 * @iris_platform_data: a structure for platform data
 * @iris_firmware_data: a pointer to the firmware (or HFI) specific data
 * @iris_firmware_desc: a pointer to the firmware-specific descriptive data
 * @ubwc_cfg: UBWC configuration for the platform
 * @state: current state of core
 * @iface_q_table_daddr: device address for interface queue table memory
 * @sfr_daddr: device address for SFR (Sub System Failure Reason) register memory
 * @iface_q_table_vaddr: virtual address for interface queue table memory
 * @sfr_vaddr: virtual address for SFR (Sub System Failure Reason) register memory
 * @command_queue: shared interface queue to send commands to firmware
 * @message_queue: shared interface queue to receive responses from firmware
 * @debug_queue: shared interface queue to receive debug info from firmware
 * @lock: a lock for this strucure
 * @response_packet: a pointer to response packet from fw to driver
 * @header_id: id of packet header
 * @packet_id: id of packet
 * @power: a structure for clock and bw information
 * @hfi_sys_ops: iris HFI system ops
 * @core_init_done: structure of signal completion for system response
 * @intr_status: interrupt status
 * @sys_error_handler: a delayed work for handling system fatal error
 * @instances: a list_head of all instances
 * @fw_memory: platform-owned firmware mappings retained until a successful teardown
 * @fw_loaded: firmware authenticated and not yet shut down successfully
 * @irq_enabled: SM7675 oneshot IRQ enable owned by the core lock
 * @removing: prevent initialization and IRQ enable during driver removal
 * @uke_hfi: observed SM7675 session replies by decoder or encoder
 * @inst_fw_caps_dec: an array of supported instance capabilities by decoder
 * @inst_fw_caps_enc: an array of supported instance capabilities by encoder
 * @iova_state: a pointer to an array of dma_iova_state entries reserved for restricted IOVA region
 */

struct iris_fw_memory;

struct iris_core {
	struct device				*dev;
	void __iomem				*reg_base;
	int					irq;
	struct v4l2_device			v4l2_dev;
	struct video_device			*vdev_dec;
	struct video_device			*vdev_enc;
	const struct v4l2_file_operations	*iris_v4l2_file_ops;
	const struct v4l2_ioctl_ops		*iris_v4l2_ioctl_ops_dec;
	const struct v4l2_ioctl_ops		*iris_v4l2_ioctl_ops_enc;
	const struct vb2_ops			*iris_vb2_ops;
	struct icc_bulk_data			*icc_tbl;
	u32					icc_count;
	struct dev_pm_domain_list		*pmdomain_tbl;
	struct dev_pm_domain_list		*opp_pmdomain_tbl;
	struct clk_bulk_data			*clock_tbl;
	u32					clk_count;
	struct reset_control_bulk_data		*resets;
	struct reset_control_bulk_data		*controller_resets;
	const struct iris_platform_data		*iris_platform_data;
	const struct iris_firmware_data		*iris_firmware_data;
	const struct iris_firmware_desc		*iris_firmware_desc;
	struct iris_fw_memory			*fw_memory;
	bool					fw_loaded;
	bool					irq_enabled;
	bool					removing;
	const struct qcom_ubwc_cfg_data		*ubwc_cfg;
	enum iris_core_state			state;
	dma_addr_t				iface_q_table_daddr;
	dma_addr_t				sfr_daddr;
	void					*iface_q_table_vaddr;
	void					*sfr_vaddr;
	struct iris_iface_q_info		command_queue;
	struct iris_iface_q_info		message_queue;
	struct iris_iface_q_info		debug_queue;
	struct mutex				lock; /* lock for core related operations */
	u8					*response_packet;
	u32					header_id;
	u32					packet_id;
	struct iris_core_power			power;
	const struct iris_hfi_sys_ops		*hfi_sys_ops;
	struct completion			core_init_done;
	u32					intr_status;
	struct delayed_work			sys_error_handler;
	struct list_head			instances;
	/* encoder and decoder have overlapping caps, so two different arrays are required */
	struct platform_inst_fw_cap		inst_fw_caps_dec[INST_FW_CAP_MAX];
	struct platform_inst_fw_cap		inst_fw_caps_enc[INST_FW_CAP_MAX];
	atomic64_t			uke_hfi[2][UKE_HFI_COUNTERS];
	struct dma_iova_state			*iova_state;
};

int iris_core_init(struct iris_core *core);
void iris_core_deinit(struct iris_core *core);

#endif
