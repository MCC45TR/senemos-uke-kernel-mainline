// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2020, Linaro Limited

#include <dt-bindings/sound/qcom,q6dsp-lpass-ports.h>
#include <dt-bindings/soc/qcom,gpr.h>
#include <linux/capability.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-map-ops.h>
#include <linux/iommu.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/overflow.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/soc/qcom/apr.h>
#include <linux/wait.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <sound/pcm.h>
#include <sound/uke-fs19xx-guard.h>
#include "audioreach.h"
#include "q6apm.h"
#include "uke-fs19xx-runtime.h"
#include "uke-fs19xx-vi-session.h"

/* Graph Management */
struct apm_graph_mgmt_cmd {
	struct apm_module_param_data param_data;
	uint32_t num_sub_graphs;
	uint32_t sub_graph_id_list[];
} __packed;

#define APM_GRAPH_MGMT_PSIZE(p, n) ALIGN(struct_size(p, sub_graph_id_list, n), 8)

static struct q6apm *g_apm;
static DEFINE_MUTEX(g_apm_lock);
static atomic_t apm_state_token = ATOMIC_INIT(0);

int q6apm_send_cmd_sync(struct q6apm *apm, const struct gpr_pkt *pkt,
			uint32_t rsp_opcode)
{
	gpr_device_t *gdev = apm->gdev;

	return audioreach_send_cmd_sync(&gdev->dev, gdev, &apm->result, &apm->lock,
					NULL, &apm->wait, pkt, rsp_opcode);
}

static struct audioreach_graph *q6apm_get_audioreach_graph(struct q6apm *apm, uint32_t graph_id)
{
	struct audioreach_graph_info *info;
	struct audioreach_graph *graph;
	int id, ret;

	if (graph_id >= INT_MAX)
		return ERR_PTR(-EINVAL);

	guard(mutex)(&apm->cmd_lock);
	if (apm->removing)
		return ERR_PTR(-ENODEV);

	mutex_lock(&apm->lock);
	graph = idr_find(&apm->graph_idr, graph_id);
	if (graph) {
		ret = graph->state;
		if (ret >= 0 && !kref_get_unless_zero(&graph->refcount))
			ret = -EBUSY;
		mutex_unlock(&apm->lock);
		return ret < 0 ? ERR_PTR(ret) : graph;
	}
	mutex_unlock(&apm->lock);

	info = idr_find(&apm->graph_info_idr, graph_id);

	if (!info)
		return ERR_PTR(-ENODEV);

	graph = kzalloc_obj(*graph);
	if (!graph)
		return ERR_PTR(-ENOMEM);

	graph->apm = apm;
	graph->info = info;
	graph->id = graph_id;
	ret = q6apm_fs19xx_claim(graph);
	if (ret) {
		kfree(graph);
		return ERR_PTR(ret);
	}

	graph->graph = audioreach_alloc_graph_pkt(apm, info);
	if (IS_ERR(graph->graph)) {
		void *err = graph->graph;

		q6apm_fs19xx_release(graph);
		kfree(graph);
		return ERR_CAST(err);
	}

	kref_init(&graph->refcount);
	mutex_lock(&apm->lock);
	id = idr_alloc(&apm->graph_idr, graph, graph_id, graph_id + 1, GFP_KERNEL);
	if (id < 0) {
		dev_err(apm->dev, "Unable to allocate graph id (%d)\n", graph_id);
		kfree(graph->graph);
		q6apm_fs19xx_release(graph);
		kfree(graph);
		mutex_unlock(&apm->lock);
		return ERR_PTR(id);
	}
	mutex_unlock(&apm->lock);

	ret = q6apm_send_cmd_sync(apm, graph->graph, 0);
	if (ret < 0) {
		/* Retain the ID until removal; remote ownership may be ambiguous. */
		graph->state = ret;
		q6apm_fs19xx_release(graph);
		dev_err(apm->dev, "Graph %u OPEN failed: %d; ID quarantined\n",
			graph_id, ret);
		return ERR_PTR(ret);
	}

	return graph;
}

static int audioreach_graph_mgmt_cmd_select(struct audioreach_graph *graph,
					   u32 opcode, u32 feedback_id,
					   bool feedback_only)
{
	struct audioreach_graph_info *info = graph->info;
	int num_sub_graphs = info->num_sub_graphs;
	bool defer_capture = graph->uke_vi_capture && opcode != APM_CMD_GRAPH_CLOSE;
	struct apm_module_param_data *param_data;
	struct apm_graph_mgmt_cmd *mgmt_cmd;
	struct audioreach_sub_graph *sg;
	struct q6apm *apm = graph->apm;
	struct gpr_pkt *pkt __free(kfree) = NULL;
	int i = 0, payload_size;

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	if (opcode == APM_CMD_GRAPH_CLOSE && graph->uke_vi_capture_closed)
		defer_capture = true;
#endif
	if (feedback_id && feedback_only) {
		num_sub_graphs = 1;
	} else {
		num_sub_graphs -= !!feedback_id;
		num_sub_graphs -= defer_capture;
	}
	if (num_sub_graphs <= 0)
		return -EINVAL;

	payload_size = APM_GRAPH_MGMT_PSIZE(mgmt_cmd, num_sub_graphs);
	pkt = audioreach_alloc_apm_cmd_pkt(payload_size, opcode, 0);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	mgmt_cmd = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;

	mgmt_cmd->num_sub_graphs = num_sub_graphs;

	param_data = &mgmt_cmd->param_data;
	param_data->module_instance_id = APM_MODULE_INSTANCE_ID;
	param_data->param_id = APM_PARAM_ID_SUB_GRAPH_LIST;
	param_data->param_size = payload_size - APM_MODULE_PARAM_DATA_SIZE;

	list_for_each_entry(sg, &info->sg_list, node) {
		if (defer_capture && sg->sub_graph_id == UKE_FS19XX_CAPTURE_SG_ID)
			continue;
		if (feedback_id && (sg->sub_graph_id == feedback_id) != feedback_only)
			continue;
		if (i == num_sub_graphs)
			return -EINVAL;
		mgmt_cmd->sub_graph_id_list[i++] = sg->sub_graph_id;
	}
	if (i != num_sub_graphs)
		return -EINVAL;

	return q6apm_send_cmd_sync(apm, pkt, 0);
}

static int audioreach_graph_mgmt_cmd(struct audioreach_graph *graph, u32 opcode)
{
	return audioreach_graph_mgmt_cmd_select(graph, opcode, 0, false);
}

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
static int q6apm_vi_session_close(struct audioreach_graph *graph)
{
	int ret;

	if (!graph->vi)
		return 0;
	ret = uke_vi_session_close(graph->vi, &graph->uke_vi_capture_closed);
	if (!ret)
		graph->vi = NULL;
	return ret;
}
#endif

static void q6apm_put_audioreach_graph(struct kref *ref)
{
	struct audioreach_graph *graph;
	struct q6apm *apm;

	graph = container_of(ref, struct audioreach_graph, refcount);
	apm = graph->apm;
	guard(mutex)(&apm->cmd_lock);

	q6apm_fs19xx_quiesce(graph);
#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	if (graph->vi)
		q6apm_vi_session_close(graph);
	put_device(graph->vi_dma_dev);
#endif
	graph->state = audioreach_graph_mgmt_cmd(graph, APM_CMD_GRAPH_CLOSE);
#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	/* The service CLOSE cannot acknowledge private DMA ownership. */
	if (!graph->state && graph->vi)
		graph->state = -EIO;
#endif
	q6apm_fs19xx_release(graph);
	if (graph->state < 0) {
		/* Keep the ID reserved while DSP graph ownership is uncertain. */
		dev_err(apm->dev, "Graph %u CLOSE failed: %d; ID quarantined\n",
			graph->id, graph->state);
		return;
	}

	mutex_lock(&apm->lock);
	graph = idr_remove(&apm->graph_idr, graph->id);
	mutex_unlock(&apm->lock);

	kfree(graph->graph);
	kfree(graph);
}

static void q6apm_purge_failed_graphs(struct q6apm *apm)
{
	struct audioreach_graph *graph;
	int id;

	guard(mutex)(&apm->cmd_lock);
	guard(mutex)(&apm->lock);
	idr_for_each_entry(&apm->graph_idr, graph, id) {
		if (graph->state >= 0)
			continue;
		idr_remove(&apm->graph_idr, id);
#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
		if (graph->vi)
			uke_vi_session_quarantine(graph->vi);
#endif
		kfree(graph->graph);
		kfree(graph);
	}
}


/*
 * The Uke ADSP can miss the first readiness query while the services
 * start. Only this read-only request may be repeated. Share one normal
 * command deadline and retire the first token before sending the next.
 * g_apm_lock pins the service and serializes readiness callers.
 */
static int q6apm_uke_query_state(struct q6apm *apm, struct gpr_pkt *pkt)
{
	unsigned long deadline, until, now, flags;
	int ret;
	u32 token;

	guard(mutex)(&apm->lock);
	now = jiffies;
	deadline = now + 5 * HZ;
	until = now + (5 * HZ) / 2;

	for (;;) {
		if (!READ_ONCE(apm->gdev->svc.callback))
			return -ENODEV;
		token = atomic_inc_return(&apm_state_token);
		if (!token)
			token = atomic_inc_return(&apm_state_token);
		pkt->hdr.token = token;

		spin_lock_irqsave(&apm->state_lock, flags);
		apm->state_token = token;
		apm->state = 0;
		spin_unlock_irqrestore(&apm->state_lock, flags);

		ret = gpr_send_pkt(apm->gdev, pkt);
		if (ret < 0) {
			spin_lock_irqsave(&apm->state_lock, flags);
			WRITE_ONCE(apm->state_token, 0);
			spin_unlock_irqrestore(&apm->state_lock, flags);
			return ret;
		}
		now = jiffies;
		if (time_before(now, until))
			wait_event_timeout(apm->wait, !READ_ONCE(apm->state_token),
					   until - now);

		spin_lock_irqsave(&apm->state_lock, flags);
		if (!apm->state_token)
			ret = apm->state;
		else
			ret = -ETIMEDOUT;
		WRITE_ONCE(apm->state_token, 0);
		spin_unlock_irqrestore(&apm->state_lock, flags);

		if (ret != -ETIMEDOUT || until == deadline ||
		    !time_before(jiffies, deadline))
			break;
		dev_dbg(apm->dev, "Retrying initial SPF readiness query\n");
		until = deadline;
	}
	if (ret == -ETIMEDOUT)
		dev_err(apm->dev, "CMD timeout for [%x] opcode\n", pkt->hdr.opcode);
	else if (ret == -EREMOTEIO)
		dev_err(apm->dev, "DSP rejected SPF readiness query\n");

	return ret;
}

static int q6apm_get_apm_state(struct q6apm *apm)
{
	struct gpr_pkt *pkt __free(kfree) = audioreach_alloc_apm_cmd_pkt(0,
								APM_CMD_GET_SPF_STATE, 0);
	u32 token;
	unsigned long flags;
	int ret, state;

	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	if (of_machine_is_compatible("xiaomi,uke") && !apm->spf_seen) {
		ret = q6apm_uke_query_state(apm, pkt);
		if (ret >= 0)
			apm->spf_seen = true;
		return ret;
	}

	token = atomic_inc_return(&apm_state_token);
	if (!token)
		token = atomic_inc_return(&apm_state_token);
	pkt->hdr.token = token;
	spin_lock_irqsave(&apm->state_lock, flags);
	apm->state_token = token;
	apm->state = 0;
	spin_unlock_irqrestore(&apm->state_lock, flags);
	ret = q6apm_send_cmd_sync(apm, pkt, APM_CMD_RSP_GET_SPF_STATE);
	spin_lock_irqsave(&apm->state_lock, flags);
	WRITE_ONCE(apm->state_token, 0);
	state = apm->state;
	spin_unlock_irqrestore(&apm->state_lock, flags);
	if (ret < 0)
		return ret;

	return state;
}

bool q6apm_is_adsp_ready(void)
{
	bool ready = false;

	mutex_lock(&g_apm_lock);
	if (g_apm && READ_ONCE(g_apm->gdev->svc.callback))
		ready = q6apm_get_apm_state(g_apm) == 1;
	mutex_unlock(&g_apm_lock);

	return ready;
}
EXPORT_SYMBOL_GPL(q6apm_is_adsp_ready);

static struct audioreach_module *__q6apm_find_module_by_mid(struct q6apm *apm,
						    struct audioreach_graph_info *info,
						    uint32_t mid)
{
	struct audioreach_container *container;
	struct audioreach_sub_graph *sgs;
	struct audioreach_module *module;

	list_for_each_entry(sgs, &info->sg_list, node) {
		list_for_each_entry(container, &sgs->container_list, node) {
			list_for_each_entry(module, &container->modules_list, node) {
				if (mid == module->module_id)
					return module;
			}
		}
	}

	return NULL;
}

int q6apm_graph_media_format_shmem(struct q6apm_graph *graph,
				   struct audioreach_module_config *cfg)
{
	struct audioreach_module *module;

	if (cfg->direction == SNDRV_PCM_STREAM_CAPTURE) {
		module = q6apm_find_module_by_mid(graph, MODULE_ID_SH_MEM_PUSH_MODE);
		if (!module)
			module = q6apm_find_module_by_mid(graph, MODULE_ID_RD_SHARED_MEM_EP);
	} else {
		module = q6apm_find_module_by_mid(graph, MODULE_ID_SH_MEM_PULL_MODE);
		if (!module)
			module = q6apm_find_module_by_mid(graph, MODULE_ID_WR_SHARED_MEM_EP);
	}

	if (!module) {
		dev_err(graph->dev, "No SHMEM module found in graph\n");
		return -ENODEV;
	}

	return audioreach_set_media_format(graph, module, cfg);
}
EXPORT_SYMBOL_GPL(q6apm_graph_media_format_shmem);

static int __q6apm_map_memory_fixed_region(struct device *dev, unsigned int graph_id,
					   phys_addr_t phys, size_t sz, bool is_pos_buf)
{
	struct audioreach_graph_info *info;
	struct q6apm *apm = dev_get_drvdata(dev->parent);
	struct apm_shared_map_region_payload *mregions;
	struct apm_cmd_shared_mem_map_regions *cmd;
	int payload_size = sizeof(*cmd) + (sizeof(*mregions));
	uint32_t buf_sz;
	void *p;
	uint32_t pos_mask = is_pos_buf ? APM_MMAP_TOKEN_MAP_TYPE_POS_BUF : 0;
	struct gpr_pkt *pkt __free(kfree) = audioreach_alloc_apm_cmd_pkt(payload_size,
					APM_CMD_SHARED_MEM_MAP_REGIONS, (graph_id | pos_mask));

	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	info = idr_find(&apm->graph_info_idr, graph_id);
	if (!info)
		return -ENODEV;

	if (is_pos_buf) {
		if (info->pos_buf_mem_map_handle)
			return 0;
	} else {
		if (info->mem_map_handle)
			return 0;
	}

	/* DSP expects size should be aligned to 4K */
	buf_sz = ALIGN(sz, 4096);

	p = (void *)pkt + GPR_HDR_SIZE;
	cmd = p;
	cmd->mem_pool_id = APM_MEMORY_MAP_SHMEM8_4K_POOL;
	cmd->num_regions = 1;
	if (is_pos_buf)
		cmd->property_flag = 0x2;
	else
		cmd->property_flag = 0x0;

	mregions = p + sizeof(*cmd);

	mregions->shm_addr_lsw = lower_32_bits(phys);
	mregions->shm_addr_msw = upper_32_bits(phys);
	mregions->mem_size_bytes = buf_sz;

	return q6apm_send_cmd_sync(apm, pkt, APM_CMD_RSP_SHARED_MEM_MAP_REGIONS);
}

int q6apm_map_pos_buffer(struct device *dev, unsigned int graph_id, phys_addr_t phys, size_t sz)
{
	return __q6apm_map_memory_fixed_region(dev, graph_id, phys, sz, true);
}
EXPORT_SYMBOL_GPL(q6apm_map_pos_buffer);

int q6apm_map_memory_fixed_region(struct device *dev, unsigned int graph_id,
				  phys_addr_t phys, size_t sz)
{
	return __q6apm_map_memory_fixed_region(dev, graph_id, phys, sz, false);
}
EXPORT_SYMBOL_GPL(q6apm_map_memory_fixed_region);

int q6apm_alloc_fragments(struct q6apm_graph *graph, unsigned int dir, phys_addr_t phys,
				size_t period_sz, unsigned int periods)
{
	struct audioreach_graph_data *data;
	struct audio_buffer *buf;
	phys_addr_t last;
	size_t total_size;
	int cnt;

	if ((dir != SNDRV_PCM_STREAM_PLAYBACK && dir != SNDRV_PCM_STREAM_CAPTURE) ||
	    !periods || periods > APM_WRITE_TOKEN_MASK + 1 || !period_sz ||
	    period_sz > (APM_WRITE_TOKEN_LEN_MASK >> APM_WRITE_TOKEN_LEN_SHIFT) ||
	    check_mul_overflow(period_sz, (size_t)periods, &total_size) ||
	    check_add_overflow(phys, (phys_addr_t)(total_size - 1), &last))
		return -EINVAL;

	if (dir == SNDRV_PCM_STREAM_PLAYBACK)
		data = &graph->rx_data;
	else
		data = &graph->tx_data;

	guard(mutex)(&graph->lock);

	if (data->buf) {
		if (data->num_periods != periods || data->buf[0].size != period_sz ||
		    data->buf[0].phys != phys)
			return -EBUSY;
		return 0;
	}

	buf = kzalloc_objs(struct audio_buffer, periods);
	if (!buf)
		return -ENOMEM;

	data->buf = buf;
	data->dsp_buf = 0;
	atomic_set(&data->hw_ptr, 0);

	buf[0].phys = phys;
	buf[0].size = period_sz;

	for (cnt = 1; cnt < periods; cnt++) {
		if (period_sz > 0) {
			buf[cnt].phys = buf[0].phys + (cnt * period_sz);
			buf[cnt].size = period_sz;
		}
	}
	data->num_periods = periods;

	return 0;
}
EXPORT_SYMBOL_GPL(q6apm_alloc_fragments);

static int __q6apm_unmap_memory_fixed_region(struct q6apm *apm, unsigned int graph_id,
					     bool is_pos_buf)
{
	struct apm_cmd_shared_mem_unmap_regions *cmd;
	struct audioreach_graph_info *info;
	uint32_t mem_map_handle;
	uint32_t pos_mask = is_pos_buf ? APM_MMAP_TOKEN_MAP_TYPE_POS_BUF : 0;
	struct gpr_pkt *pkt __free(kfree) = audioreach_alloc_apm_cmd_pkt(sizeof(*cmd),
					APM_CMD_SHARED_MEM_UNMAP_REGIONS, (graph_id | pos_mask));
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	info = idr_find(&apm->graph_info_idr, graph_id);
	if (!info)
		return -ENODEV;

	if (is_pos_buf) {
		if (!info->pos_buf_mem_map_handle)
			return 0;
		mem_map_handle = info->pos_buf_mem_map_handle;
	} else {

		if (!info->mem_map_handle)
			return 0;
		mem_map_handle = info->mem_map_handle;
	}

	cmd = (void *)pkt + GPR_HDR_SIZE;
	cmd->mem_map_handle = mem_map_handle;

	return q6apm_send_cmd_sync(apm, pkt, APM_CMD_SHARED_MEM_UNMAP_REGIONS);
}

int q6apm_unmap_memory_fixed_region(struct device *dev, unsigned int graph_id)
{
	return __q6apm_unmap_memory_fixed_region(dev_get_drvdata(dev->parent),
						 graph_id, false);
}
EXPORT_SYMBOL_GPL(q6apm_unmap_memory_fixed_region);

int q6apm_unmap_pos_buffer(struct device *dev, unsigned int graph_id)
{
	return __q6apm_unmap_memory_fixed_region(dev_get_drvdata(dev->parent),
						 graph_id, true);
}
EXPORT_SYMBOL_GPL(q6apm_unmap_pos_buffer);

int q6apm_free_fragments(struct q6apm_graph *graph, unsigned int dir)
{
	audioreach_graph_free_buf(graph);

	return 0;
}
EXPORT_SYMBOL_GPL(q6apm_free_fragments);

int q6apm_remove_initial_silence(struct device *dev, struct q6apm_graph *graph, uint32_t samples)
{
	struct audioreach_module *module;

	module = q6apm_find_module_by_mid(graph, MODULE_ID_PLACEHOLDER_DECODER);
	if (!module)
		return -ENODEV;

	return audioreach_send_u32_param(graph, module, PARAM_ID_REMOVE_INITIAL_SILENCE, samples);
}
EXPORT_SYMBOL_GPL(q6apm_remove_initial_silence);

int q6apm_remove_trailing_silence(struct device *dev, struct q6apm_graph *graph, uint32_t samples)
{
	struct audioreach_module *module;

	module = q6apm_find_module_by_mid(graph, MODULE_ID_PLACEHOLDER_DECODER);
	if (!module)
		return -ENODEV;

	return audioreach_send_u32_param(graph, module, PARAM_ID_REMOVE_TRAILING_SILENCE, samples);
}
EXPORT_SYMBOL_GPL(q6apm_remove_trailing_silence);

int q6apm_enable_compress_module(struct device *dev, struct q6apm_graph *graph, bool en)
{
	struct audioreach_module *module;

	module = q6apm_find_module_by_mid(graph, MODULE_ID_PLACEHOLDER_DECODER);
	if (!module)
		return -ENODEV;

	return audioreach_send_u32_param(graph, module, PARAM_ID_MODULE_ENABLE, en);
}
EXPORT_SYMBOL_GPL(q6apm_enable_compress_module);

int q6apm_set_real_module_id(struct device *dev, struct q6apm_graph *graph,
			     uint32_t codec_id)
{
	struct audioreach_module *module;
	uint32_t module_id;

	module = q6apm_find_module_by_mid(graph, MODULE_ID_PLACEHOLDER_DECODER);
	if (!module)
		return -ENODEV;

	switch (codec_id) {
	case SND_AUDIOCODEC_MP3:
		module_id = MODULE_ID_MP3_DECODE;
		break;
	case SND_AUDIOCODEC_AAC:
		module_id = MODULE_ID_AAC_DEC;
		break;
	case SND_AUDIOCODEC_FLAC:
		module_id = MODULE_ID_FLAC_DEC;
		break;
	case SND_AUDIOCODEC_ALAC:
		if (!of_machine_is_compatible("xiaomi,uke"))
			return -EINVAL;
		module_id = 0x0700102b;
		break;
	case SND_AUDIOCODEC_APE:
		if (!of_machine_is_compatible("xiaomi,uke"))
			return -EINVAL;
		module_id = 0x0700102c;
		break;
	case SND_AUDIOCODEC_VORBIS:
		if (!of_machine_is_compatible("xiaomi,uke"))
			return -EINVAL;
		module_id = 0x07001030;
		break;
	case SND_AUDIOCODEC_OPUS_RAW:
		module_id = MODULE_ID_OPUS_DEC;
		break;
	default:
		return -EINVAL;
	}

	return audioreach_send_u32_param(graph, module, PARAM_ID_REAL_MODULE_ID,
					 module_id);
}
EXPORT_SYMBOL_GPL(q6apm_set_real_module_id);

/* Validate the whole backend before sending any endpoint configuration. */
static bool q6apm_usb_graph_valid(struct audioreach_graph_info *info)
{
	struct audioreach_sub_graph *sg;
	struct audioreach_container *container;
	struct audioreach_module *module;
	unsigned int sinks = 0;

	list_for_each_entry(sg, &info->sg_list, node) {
		list_for_each_entry(container, &sg->container_list, node) {
			list_for_each_entry(module, &container->modules_list, node) {
				switch (module->module_id) {
				case MODULE_ID_USB_AUDIO_SINK:
					if (module->data_format != DATA_FORMAT_FIXED_POINT || ++sinks > 1)
						return false;
					break;
				case MODULE_ID_GAIN:
				case MODULE_ID_PCM_CNV:
				case MODULE_ID_MFC:
					break;
				default:
					return false;
				}
			}
		}
	}
	return sinks == 1;
}

int q6apm_graph_media_format_pcm(struct q6apm_graph *graph, struct audioreach_module_config *cfg)
{
	struct audioreach_module_config protected_cfg;
	struct audioreach_graph_info *info = graph->info;
	struct audioreach_sub_graph *sgs;
	struct audioreach_container *container;
	struct audioreach_module *module;
	int ret;

	if (info->id == USB_RX &&
	    (!cfg->usb_rx || !q6apm_usb_graph_valid(info)))
		return -EINVAL;

	if (q6apm_fs19xx_graph(graph)) {
		if (cfg->sample_rate != 48000 || cfg->num_channels != 4 || cfg->bit_width != 16)
			return -EINVAL;
		protected_cfg = *cfg;
		protected_cfg.bit_width = 32;
		protected_cfg.bits_per_sample = 32;
		cfg = &protected_cfg;
	}

	list_for_each_entry(sgs, &info->sg_list, node) {
		list_for_each_entry(container, &sgs->container_list, node) {
			list_for_each_entry(module, &container->modules_list, node) {
				if ((module->module_id == MODULE_ID_WR_SHARED_MEM_EP) ||
					(module->module_id == MODULE_ID_RD_SHARED_MEM_EP) ||
					(module->module_id == MODULE_ID_SH_MEM_PULL_MODE) ||
					(module->module_id == MODULE_ID_SH_MEM_PUSH_MODE))
					continue;

				ret = audioreach_set_media_format(graph, module, cfg);
				if (ret)
					return ret;
			}
		}
	}

	return 0;

}
EXPORT_SYMBOL_GPL(q6apm_graph_media_format_pcm);

int q6apm_write_async(struct q6apm_graph *graph, uint32_t len, uint32_t msw_ts,
		      uint32_t lsw_ts, uint32_t wflags)
{
	struct apm_data_cmd_wr_sh_mem_ep_data_buffer_v2 *write_buffer;
	struct audio_buffer *ab;
	int ret;

	if (!len || len > (APM_WRITE_TOKEN_LEN_MASK >> APM_WRITE_TOKEN_LEN_SHIFT))
		return -EINVAL;

	guard(mutex)(&graph->lock);
	if (!graph->rx_data.buf || graph->rx_data.dsp_buf >= graph->rx_data.num_periods)
		return -EINVAL;
	ab = &graph->rx_data.buf[graph->rx_data.dsp_buf];
	if (len > ab->size)
		return -EINVAL;

	struct gpr_pkt *pkt __free(kfree) = audioreach_alloc_pkt(sizeof(*write_buffer),
					DATA_CMD_WR_SH_MEM_EP_DATA_BUFFER_V2,
					graph->rx_data.dsp_buf | (len << APM_WRITE_TOKEN_LEN_SHIFT),
					graph->port->id, graph->shm_iid);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	write_buffer = (void *)pkt + GPR_HDR_SIZE;

	write_buffer->buf_addr_lsw = lower_32_bits(ab->phys);
	write_buffer->buf_addr_msw = upper_32_bits(ab->phys);
	write_buffer->buf_size = len;
	write_buffer->timestamp_lsw = lsw_ts;
	write_buffer->timestamp_msw = msw_ts;
	write_buffer->mem_map_handle = graph->info->mem_map_handle;
	write_buffer->flags = wflags;

	ret = gpr_send_port_pkt(graph->port, pkt);
	if (ret < 0)
		return ret;

	graph->rx_data.dsp_buf++;

	if (graph->rx_data.dsp_buf >= graph->rx_data.num_periods)
		graph->rx_data.dsp_buf = 0;

	return ret;
}
EXPORT_SYMBOL_GPL(q6apm_write_async);

int q6apm_read(struct q6apm_graph *graph)
{
	struct data_cmd_rd_sh_mem_ep_data_buffer_v2 *read_buffer;
	struct audioreach_graph_data *port;
	struct audio_buffer *ab;
	int ret;

	guard(mutex)(&graph->lock);
	port = &graph->tx_data;
	if (!port->buf || port->dsp_buf >= port->num_periods)
		return -EINVAL;
	ab = &port->buf[port->dsp_buf];

	struct gpr_pkt *pkt __free(kfree) = audioreach_alloc_pkt(sizeof(*read_buffer),
					DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2,
					graph->tx_data.dsp_buf, graph->port->id, graph->shm_iid);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	read_buffer = (void *)pkt + GPR_HDR_SIZE;

	read_buffer->buf_addr_lsw = lower_32_bits(ab->phys);
	read_buffer->buf_addr_msw = upper_32_bits(ab->phys);
	read_buffer->mem_map_handle = graph->info->mem_map_handle;
	read_buffer->buf_size = ab->size;

	ret = gpr_send_port_pkt(graph->port, pkt);
	if (ret < 0)
		return ret;

	port->dsp_buf++;

	if (port->dsp_buf >= port->num_periods)
		port->dsp_buf = 0;

	return ret;
}
EXPORT_SYMBOL_GPL(q6apm_read);

int q6apm_get_hw_pointer(struct q6apm_graph *graph, int dir)
{
	struct audioreach_graph_data *data;

	if (dir == SNDRV_PCM_STREAM_PLAYBACK)
		data = &graph->rx_data;
	else
		data = &graph->tx_data;

	return (int)atomic_read(&data->hw_ptr);
}
EXPORT_SYMBOL_GPL(q6apm_get_hw_pointer);

static int graph_callback(const struct gpr_resp_pkt *data, void *priv, int op)
{
	struct data_cmd_rsp_rd_sh_mem_ep_data_buffer_done_v2 *rd_done;
	struct data_cmd_rsp_wr_sh_mem_ep_data_buffer_done_v2 *done;
	struct apm_module_event *event;
	const struct gpr_ibasic_rsp_result_t *result;
	struct q6apm_graph *graph = priv;
	const struct gpr_hdr *hdr = &data->hdr;
	struct device *dev = graph->dev;
	uint32_t client_event;
	phys_addr_t phys;
	int token;

	result = data->payload;

	switch (hdr->opcode) {
	case APM_EVENT_MODULE_TO_CLIENT:
		if (!data->payload || data->payload_size < (int)sizeof(*event))
			return -EINVAL;
		event = data->payload;
		if (event->event_payload_size > data->payload_size - sizeof(*event))
			return -EINVAL;
		switch (event->event_id) {
		case EVENT_ID_SH_MEM_PULL_PUSH_MODE_WATERMARK:
			client_event = APM_CLIENT_EVENT_WATERMARK_EVENT;
			if (graph->cb)
				graph->cb(client_event, hdr->token, data->payload, graph->priv);
			break;
		}

		break;
	case DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE_V2:
		if (!data->payload || data->payload_size < (int)sizeof(*done))
			return -EINVAL;
		if (!graph->ar_graph)
			break;
		done = data->payload;
		if (done->status)
			return -EIO;
		client_event = APM_CLIENT_EVENT_DATA_WRITE_DONE;
		mutex_lock(&graph->lock);
		token = hdr->token & APM_WRITE_TOKEN_MASK;

		if (!graph->rx_data.buf) {
			mutex_unlock(&graph->lock);
			break;
		}
		if (token >= graph->rx_data.num_periods ||
		    (hdr->token >> APM_WRITE_TOKEN_LEN_SHIFT) > graph->rx_data.buf[token].size) {
			mutex_unlock(&graph->lock);
			return -EINVAL;
		}
		phys = graph->rx_data.buf[token].phys;
		mutex_unlock(&graph->lock);
		if (lower_32_bits(phys) == done->buf_addr_lsw &&
		    upper_32_bits(phys) == done->buf_addr_msw) {
			/* token numbering starts at 0 */
			atomic_set(&graph->rx_data.hw_ptr, token + 1);
			graph->result.opcode = hdr->opcode;
			graph->result.status = done->status;
			if (graph->cb)
				graph->cb(client_event, hdr->token, data->payload, graph->priv);
		} else {
			dev_err(dev, "WR BUFF Unexpected addr %08x-%08x\n", done->buf_addr_lsw,
				done->buf_addr_msw);
			return -EINVAL;
		}

		break;
	case DATA_CMD_RSP_RD_SH_MEM_EP_DATA_BUFFER_V2:
		if (!data->payload || data->payload_size < (int)sizeof(*rd_done))
			return -EINVAL;
		if (!graph->ar_graph)
			break;
		rd_done = data->payload;
		if (rd_done->status)
			return -EIO;
		client_event = APM_CLIENT_EVENT_DATA_READ_DONE;
		mutex_lock(&graph->lock);
		if (!graph->tx_data.buf) {
			mutex_unlock(&graph->lock);
			break;
		}
		if (hdr->token >= graph->tx_data.num_periods ||
		    rd_done->data_size > graph->tx_data.buf[hdr->token].size) {
			mutex_unlock(&graph->lock);
			return -EINVAL;
		}
		phys = graph->tx_data.buf[hdr->token].phys;
		mutex_unlock(&graph->lock);
		if (upper_32_bits(phys) == rd_done->buf_addr_msw &&
		    lower_32_bits(phys) == rd_done->buf_addr_lsw) {
			/* token numbering starts at 0 */
			atomic_set(&graph->tx_data.hw_ptr, hdr->token + 1);
			graph->result.opcode = hdr->opcode;
			graph->result.status = rd_done->status;
			if (graph->cb)
				graph->cb(client_event, hdr->token, data->payload, graph->priv);
		} else {
			dev_err(dev, "RD BUFF Unexpected addr %08x-%08x\n", rd_done->buf_addr_lsw,
				rd_done->buf_addr_msw);
			return -EINVAL;
		}
		break;
	case DATA_CMD_WR_SH_MEM_EP_EOS_RENDERED:
		client_event = APM_CLIENT_EVENT_CMD_EOS_DONE;
		if (graph->cb)
			graph->cb(client_event, hdr->token, data->payload, graph->priv);
		break;
	case GPR_BASIC_RSP_RESULT:
		if (!data->payload || data->payload_size < (int)sizeof(*result))
			return -EINVAL;
		switch (result->opcode) {
		case APM_CMD_SHARED_MEM_MAP_REGIONS:
		case DATA_CMD_WR_SH_MEM_EP_MEDIA_FORMAT:
		case APM_CMD_REGISTER_MODULE_EVENTS:
		case APM_CMD_SET_CFG:
			graph->result.opcode = result->opcode;
			graph->result.status = result->status;
			if (result->status)
				dev_err(dev, "Error (%d) Processing 0x%08x cmd\n",
					result->status, result->opcode);
			wake_up(&graph->cmd_wait);
			break;
		default:
			break;
		}
		break;
	default:
		break;
	}
	return 0;
}

int q6apm_register_watermark_event(struct q6apm_graph *graph, int water_mark_level_bytes,
				   int num_levels)
{
	return audioreach_shmem_register_event(graph, water_mark_level_bytes, num_levels);
}
EXPORT_SYMBOL_GPL(q6apm_register_watermark_event);

int q6apm_push_pull_config(struct q6apm_graph *graph, phys_addr_t bphys,
			   phys_addr_t pphys, uint32_t size)
{
	struct audioreach_graph_info *info = graph->info;

	return audioreach_setup_push_pull(graph, bphys, pphys, info->mem_map_handle,
					  info->pos_buf_mem_map_handle, size);
}
EXPORT_SYMBOL_GPL(q6apm_push_pull_config);

bool q6apm_is_graph_in_push_pull_mode_from_id(struct device *dev, unsigned int graph_id, int dir)
{
	struct audioreach_graph_info *info;
	struct q6apm *apm = dev_get_drvdata(dev->parent);
	struct audioreach_module *module;

	info = idr_find(&apm->graph_info_idr, graph_id);
	if (!info)
		return false;

	if (dir == SNDRV_PCM_STREAM_PLAYBACK)
		module = __q6apm_find_module_by_mid(apm, info, MODULE_ID_SH_MEM_PULL_MODE);
	else
		module = __q6apm_find_module_by_mid(apm, info, MODULE_ID_SH_MEM_PUSH_MODE);

	return !!module;

}
EXPORT_SYMBOL_GPL(q6apm_is_graph_in_push_pull_mode_from_id);

bool q6apm_is_graph_in_push_pull_mode(struct q6apm_graph *graph)
{
	return graph->info->is_push_pull_mode;
}
EXPORT_SYMBOL_GPL(q6apm_is_graph_in_push_pull_mode);

static int q6apm_graph_get_module_iid(struct q6apm_graph *graph, uint32_t mid)
{
	struct audioreach_module *module;

	module = q6apm_find_module_by_mid(graph, mid);
	if (!module)
		return -ENODEV;

	return module->instance_id;
}

struct q6apm_graph *q6apm_graph_open(struct device *dev, q6apm_cb cb,
				     void *priv, int graph_id, int dir)
{
	struct q6apm *apm = dev_get_drvdata(dev->parent);
	struct audioreach_graph *ar_graph;
	struct q6apm_graph *graph;
	int ret, iid = 0;

	ar_graph = q6apm_get_audioreach_graph(apm, graph_id);
	if (IS_ERR(ar_graph)) {
		dev_err(dev, "No graph found with id %d\n", graph_id);
		return ERR_CAST(ar_graph);
	}

	graph = kzalloc_obj(*graph);
	if (!graph) {
		ret = -ENOMEM;
		goto put_ar_graph;
	}

	graph->apm = apm;
	graph->priv = priv;
	graph->cb = cb;
	graph->info = ar_graph->info;
	graph->ar_graph = ar_graph;
	graph->id = ar_graph->id;
	graph->dev = dev;

	if (dir == SNDRV_PCM_STREAM_PLAYBACK) {
		iid = q6apm_graph_get_module_iid(graph, MODULE_ID_SH_MEM_PULL_MODE);
		if (iid < 0)
			iid = q6apm_graph_get_module_iid(graph, MODULE_ID_WR_SHARED_MEM_EP);
		else
			graph->info->is_push_pull_mode = true;

	} else {
		iid = q6apm_graph_get_module_iid(graph, MODULE_ID_SH_MEM_PUSH_MODE);
		if (iid < 0)
			iid = q6apm_graph_get_module_iid(graph, MODULE_ID_RD_SHARED_MEM_EP);
		else
			graph->info->is_push_pull_mode = true;
	}

	if (iid > 0)
		graph->shm_iid = iid;

	mutex_init(&graph->lock);
	init_waitqueue_head(&graph->cmd_wait);

	graph->port = gpr_alloc_port(apm->gdev, dev, graph_callback, graph);
	if (IS_ERR(graph->port)) {
		ret = PTR_ERR(graph->port);
		goto free_graph;
	}

	return graph;

free_graph:
	kfree(graph);
put_ar_graph:
	kref_put(&ar_graph->refcount, q6apm_put_audioreach_graph);
	return ERR_PTR(ret);
}
EXPORT_SYMBOL_GPL(q6apm_graph_open);

int q6apm_graph_close(struct q6apm_graph *graph)
{
	struct audioreach_graph *ar_graph = graph->ar_graph;

	gpr_free_port(graph->port);
	graph->ar_graph = NULL;
	kref_put(&ar_graph->refcount, q6apm_put_audioreach_graph);
	kfree(graph);

	return 0;
}
EXPORT_SYMBOL_GPL(q6apm_graph_close);

int q6apm_graph_prepare(struct q6apm_graph *graph)
{
	int ret;

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	guard(mutex)(&graph->apm->cmd_lock);
#endif
	ret = q6apm_fs19xx_prepare(graph);
	if (!ret)
		ret = audioreach_graph_mgmt_cmd(graph->ar_graph, APM_CMD_GRAPH_PREPARE);
	if (!ret)
		ret = q6apm_fs19xx_prepared(graph);
	if (ret)
		q6apm_fs19xx_stopped(graph, true);
	return ret;
}
EXPORT_SYMBOL_GPL(q6apm_graph_prepare);

/*
 * The Uke speaker graph's VI endpoint and TX module share subgraph 0x4013.
 * Wait for its START reply before starting playback, as the factory PAL
 * does when it starts the separate VI PCM.
 */
static int q6apm_fs19xx_start_feedback(struct audioreach_graph *graph)
{
	int ret;

	ret = audioreach_graph_mgmt_cmd_select(graph, APM_CMD_GRAPH_START,
					     UKE_FS19XX_FEEDBACK_SG_ID, true);
	if (ret)
		return ret;

	return audioreach_graph_mgmt_cmd_select(graph, APM_CMD_GRAPH_START,
					      UKE_FS19XX_FEEDBACK_SG_ID, false);
}

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
#define UKE_FS19XX_VI_FE_GRAPH_ID 1 /* MultiMedia2 Playback */

static int q6apm_vi_check_dma_dev(struct device *dev)
{
	struct iommu_fwspec *fwspec;

	if (!dev || !of_device_is_compatible(dev->of_node, "qcom,q6apm-dais") ||
	    !dev_is_dma_coherent(dev) || !device_iommu_mapped(dev))
		return -ENODEV;

	/* ARM SMMU v2 encodes the fitted mask 0x80 above stream ID 0x1001. */
	fwspec = dev_iommu_fwspec_get(dev);
	if (!fwspec || fwspec->num_ids != 2 || fwspec->ids[0] != 0x00801001 ||
	    fwspec->ids[1] != 0x1061)
		return -ENODEV;
	return 0;
}
#endif

int q6apm_graph_start(struct q6apm_graph *graph)
{
	struct audioreach_graph *ar_graph = graph->ar_graph;
	int ret;

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	guard(mutex)(&graph->apm->cmd_lock);
#endif
	if (ar_graph->start_count == 0) {
		bool protected = q6apm_fs19xx_graph(graph);

		if (protected && !q6apm_fs19xx_bsg_reusable())
			return -EBUSY;

		if (protected)
			ret = q6apm_fs19xx_start_feedback(ar_graph);
		else
			ret = audioreach_graph_mgmt_cmd(ar_graph, APM_CMD_GRAPH_START);
		if (!ret)
			ret = q6apm_fs19xx_started(graph);
		if (ret) {
			q6apm_fs19xx_stopped(graph, true);
			if (protected)
				audioreach_graph_mgmt_cmd(ar_graph, APM_CMD_GRAPH_STOP);
			return ret;
		}
	}

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	/* The dedicated VI capture graph belongs to the separately started BE. */
	if (ar_graph->id == UKE_FS19XX_VI_FE_GRAPH_ID && !ar_graph->vi_dma_dev &&
	    !q6apm_vi_check_dma_dev(graph->dev))
		ar_graph->vi_dma_dev = get_device(graph->dev);
#endif
	ar_graph->start_count++;

	return 0;
}
EXPORT_SYMBOL_GPL(q6apm_graph_start);

int q6apm_graph_stop(struct q6apm_graph *graph)
{
	struct audioreach_graph *ar_graph = graph->ar_graph;
	int ret, mute_ret;

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	guard(mutex)(&graph->apm->cmd_lock);
#endif
	if (ar_graph->start_count == 0)
		return 0;

	if (--ar_graph->start_count > 0)
		return 0;

	mute_ret = q6apm_fs19xx_stopping(graph);
	ret = audioreach_graph_mgmt_cmd(ar_graph, APM_CMD_GRAPH_STOP);
	q6apm_fs19xx_stopped(graph, mute_ret || ret);
	return mute_ret ? mute_ret : ret;
}
EXPORT_SYMBOL_GPL(q6apm_graph_stop);

int q6apm_graph_flush(struct q6apm_graph *graph)
{
#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	guard(mutex)(&graph->apm->cmd_lock);
#endif
	return audioreach_graph_mgmt_cmd(graph->ar_graph, APM_CMD_GRAPH_FLUSH);
}
EXPORT_SYMBOL_GPL(q6apm_graph_flush);

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
/* Keep peak magnitudes coarse, including when a read returned one frame. */
static unsigned int q6apm_vi_peak_bits(unsigned int peak)
{
	if (!peak)
		return 0;
	if (peak < (1U << 4))
		return 4;
	if (peak < (1U << 8))
		return 8;
	if (peak < (1U << 12))
		return 12;
	return 16;
}

static void q6apm_vi_print_halfword_stats(struct seq_file *result,
					 const struct uke_vi_snapshot *snapshot)
{
	unsigned int lane, half;

	seq_puts(result, "halfword-stats-v1 lane half positive negative zero peak-bits\n");
	for (lane = 0; lane < UKE_VI_CHANNELS; lane++) {
		for (half = 0; half < UKE_VI_HALVES; half++) {
			const struct uke_vi_halfword_stats *stats = &snapshot->words[lane].half[half];
			unsigned int positive = stats->positive;
			unsigned int negative = stats->negative;

			seq_printf(result, "%u %s %u %u %u %u\n", lane, half ? "high" : "low",
				   positive, negative, snapshot->frames - positive - negative,
				   q6apm_vi_peak_bits(stats->peak));
		}
	}

	seq_puts(result, "word-sign-v1 lane agree oppose either-zero\n");
	for (lane = 0; lane < UKE_VI_CHANNELS; lane++) {
		unsigned int agree = snapshot->words[lane].agree;
		unsigned int oppose = snapshot->words[lane].oppose;

		seq_printf(result, "%u %u %u %u\n", lane, agree, oppose,
			   snapshot->frames - agree - oppose);
	}
}

static int q6apm_vi_capture_show(struct seq_file *result, bool halfword_stats)
{
	struct q6apm *apm = result->private;
	struct uke_vi_snapshot snapshot;
	struct audioreach_graph *graph, *frontend;
	int ret, close_ret;
	unsigned int channel;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;

	guard(mutex)(&apm->cmd_lock);
	if (apm->removing)
		return -ENODEV;

	graph = idr_find(&apm->graph_idr, 40);
	if (!graph || !graph->uke_vi_capture || graph->state < 0 ||
	    !graph->start_count || !q6apm_fs19xx_running())
		return -ENODATA;
	if (graph->vi || graph->uke_vi_capture_closed)
		return -EALREADY;

	frontend = idr_find(&apm->graph_idr, UKE_FS19XX_VI_FE_GRAPH_ID);
	if (!frontend || frontend->state < 0 || !frontend->start_count)
		return -ENODATA;
	ret = q6apm_vi_check_dma_dev(frontend->vi_dma_dev);
	if (ret)
		return ret;
	graph->vi = uke_vi_session_open(apm->gdev, frontend->vi_dma_dev);
	if (IS_ERR(graph->vi)) {
		ret = PTR_ERR(graph->vi);
		graph->vi = NULL;
		return ret;
	}

	ret = uke_vi_session_sample(graph->vi, &snapshot, halfword_stats);
	close_ret = q6apm_vi_session_close(graph);
	if (close_ret) {
		dev_warn(apm->dev, "VI DMA retained until acknowledged teardown: %d\n",
			 close_ret);
		return close_ret;
	}
	if (ret)
		return ret;
	if (!q6apm_fs19xx_running())
		return -EIO;

	seq_printf(result, "frames %u\n", snapshot.frames);
	if (halfword_stats) {
		q6apm_vi_print_halfword_stats(result, &snapshot);
		return 0;
	}

	for (channel = 0; channel < UKE_VI_CHANNELS; channel++)
		seq_printf(result, "%u %d %d\n", channel,
			   snapshot.minimum[channel], snapshot.maximum[channel]);
	return 0;
}

static int q6apm_vi_snapshot_show(struct seq_file *result, void *unused)
{
	return q6apm_vi_capture_show(result, false);
}
DEFINE_SHOW_ATTRIBUTE(q6apm_vi_snapshot);

static int q6apm_vi_halfword_stats_show(struct seq_file *result, void *unused)
{
	return q6apm_vi_capture_show(result, true);
}
DEFINE_SHOW_ATTRIBUTE(q6apm_vi_halfword_stats);
#endif

static int q6apm_audio_probe(struct snd_soc_component *component)
{
	int ret = q6apm_fs19xx_controls(component);
	return ret ? ret : audioreach_tplg_init(component);
}

static void q6apm_audio_remove(struct snd_soc_component *component)
{
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct audioreach_graph_info *info;
	int id;

	/*
	 * The card core removes components before freeing the PCMs, so
	 * q6apm-dai's pcm_free() runs after the topology (and graph_info)
	 * is gone and can no longer unmap. Release the DSP mappings here,
	 * otherwise the next pcm_new() fails to map the same buffer again.
	 */
	idr_for_each_entry(&apm->graph_info_idr, info, id) {
		__q6apm_unmap_memory_fixed_region(apm, id, false);
		__q6apm_unmap_memory_fixed_region(apm, id, true);
	}

	/* remove topology */
	snd_soc_tplg_component_remove(component);
}

#define APM_AUDIO_DRV_NAME "q6apm-audio"

static const struct snd_soc_component_driver q6apm_audio_component = {
	.name		= APM_AUDIO_DRV_NAME,
	.probe		= q6apm_audio_probe,
	.remove		= q6apm_audio_remove,
	.remove_order   = SND_SOC_COMP_ORDER_LAST,
};

static int apm_probe(gpr_device_t *gdev)
{
	struct device *dev = &gdev->dev;
	struct q6apm *apm;
	int ret;

	apm = devm_kzalloc(dev, sizeof(*apm), GFP_KERNEL);
	if (!apm)
		return -ENOMEM;

	mutex_init(&apm->lock);
	mutex_init(&apm->cmd_lock);
	spin_lock_init(&apm->state_lock);
	apm->dev = dev;
	apm->gdev = gdev;
	init_waitqueue_head(&apm->wait);

	INIT_LIST_HEAD(&apm->widget_list);
	idr_init(&apm->graph_idr);
	idr_init(&apm->graph_info_idr);
	idr_init(&apm->sub_graphs_idr);
	idr_init(&apm->containers_idr);

	idr_init(&apm->modules_idr);

	dev_set_drvdata(dev, apm);
	ret = q6apm_fs19xx_init(apm);
	if (ret)
		return ret;

	ret = snd_soc_register_component(dev, &q6apm_audio_component, NULL, 0);
	if (ret < 0) {
		dev_err(dev, "failed to register q6apm: %d\n", ret);
		return ret;
	}

	ret = of_platform_populate(dev->of_node, NULL, NULL, dev);
	if (ret) {
		of_platform_depopulate(dev);
		goto unregister_component;
	}

	/* APR installs the receive callback only after this probe returns. */
	mutex_lock(&g_apm_lock);
	if (g_apm)
		ret = -EBUSY;
	else
		g_apm = apm;
	mutex_unlock(&g_apm_lock);
	if (!ret) {
#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
		apm->vi_debugfs = debugfs_create_dir("q6apm_uke", NULL);
		debugfs_create_file("vi_snapshot", 0400, apm->vi_debugfs, apm,
				    &q6apm_vi_snapshot_fops);
		debugfs_create_file("vi_halfword_stats", 0400, apm->vi_debugfs, apm,
				    &q6apm_vi_halfword_stats_fops);
#endif
		return 0;
	}

	of_platform_depopulate(dev);
unregister_component:
	snd_soc_unregister_component(dev);

	return ret;
}

static void apm_remove(gpr_device_t *gdev)
{
	struct q6apm *apm = dev_get_drvdata(&gdev->dev);

#ifdef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
	debugfs_remove(apm->vi_debugfs);
#endif
	q6apm_fs19xx_shutdown(apm);

	mutex_lock(&g_apm_lock);
	if (g_apm == apm)
		g_apm = NULL;
	mutex_unlock(&g_apm_lock);

	mutex_lock(&apm->cmd_lock);
	apm->removing = true;
	mutex_unlock(&apm->cmd_lock);
	of_platform_depopulate(&gdev->dev);
	gpr_quiesce_service(gdev);
	snd_soc_unregister_component(&gdev->dev);
	q6apm_purge_failed_graphs(apm);
}

struct audioreach_module *q6apm_find_module_by_mid(struct q6apm_graph *graph, uint32_t mid)
{
	struct audioreach_graph_info *info = graph->info;
	struct q6apm *apm = graph->apm;

	return __q6apm_find_module_by_mid(apm, info, mid);

}

static int apm_callback(const struct gpr_resp_pkt *data, void *priv, int op)
{
	gpr_device_t *gdev = priv;
	struct audioreach_graph_info *info;
	struct q6apm *apm = dev_get_drvdata(&gdev->dev);
	struct apm_cmd_rsp_shared_mem_map_regions *rsp;
	struct device *dev = &gdev->dev;
	struct gpr_ibasic_rsp_result_t *result;
	const struct gpr_hdr *hdr = &data->hdr;
	unsigned long flags;
	int graph_id, is_pos_buf;

	if (!apm)
		return 0;

	result = data->payload;

	switch (hdr->opcode) {
	case APM_CMD_RSP_GET_SPF_STATE:
		if (!data->payload || data->payload_size != sizeof(u32))
			return -EINVAL;
		if (result->opcode > 1)
			return -EINVAL;
		spin_lock_irqsave(&apm->state_lock, flags);
		if (!hdr->token || hdr->token != apm->state_token) {
			spin_unlock_irqrestore(&apm->state_lock, flags);
			return 0;
		}
		apm->result.opcode = hdr->opcode;
		apm->result.status = 0;
		/* First word of result it state */
		apm->state = result->opcode;
		WRITE_ONCE(apm->state_token, 0);
		wake_up(&apm->wait);
		spin_unlock_irqrestore(&apm->state_lock, flags);
		break;
	case GPR_BASIC_RSP_RESULT:
		if (!data->payload || data->payload_size < (int)sizeof(*result))
			return -EINVAL;
		switch (result->opcode) {
		case APM_CMD_GET_SPF_STATE:
			if (!result->status)
				break;
			spin_lock_irqsave(&apm->state_lock, flags);
			if (hdr->token && hdr->token == apm->state_token) {
				apm->result = *result;
				apm->state = -EREMOTEIO;
				WRITE_ONCE(apm->state_token, 0);
				wake_up(&apm->wait);
			}
			spin_unlock_irqrestore(&apm->state_lock, flags);
			break;
		case APM_CMD_SHARED_MEM_MAP_REGIONS:
		case APM_CMD_GRAPH_START:
		case APM_CMD_GRAPH_OPEN:
		case APM_CMD_GRAPH_PREPARE:
		case APM_CMD_GRAPH_CLOSE:
		case APM_CMD_GRAPH_FLUSH:
		case APM_CMD_GRAPH_STOP:
		case APM_CMD_SET_CFG:
			apm->result.opcode = result->opcode;
			apm->result.status = result->status;
			if (result->status)
				dev_err(dev, "Error (%d) Processing 0x%08x cmd\n", result->status,
					result->opcode);
			wake_up(&apm->wait);
			break;
		case APM_CMD_SHARED_MEM_UNMAP_REGIONS:
			if (result->status)
				dev_err(dev, "Error (%d) Processing 0x%08x cmd\n", result->status,
					result->opcode);

			graph_id = hdr->token & APM_MMAP_TOKEN_GID_MASK;
			is_pos_buf = hdr->token & APM_MMAP_TOKEN_MAP_TYPE_POS_BUF;

			info = idr_find(&apm->graph_info_idr, graph_id);
			if (!info)
				break;
			if (!result->status) {
				if (is_pos_buf)
					info->pos_buf_mem_map_handle = 0;
				else
					info->mem_map_handle = 0;
			}

			apm->result = *result;
			wake_up(&apm->wait);
			break;
		default:
			break;
		}
		break;
	case APM_CMD_RSP_SHARED_MEM_MAP_REGIONS:
		if (!data->payload || data->payload_size < (int)sizeof(*rsp))
			return -EINVAL;
		apm->result.opcode = hdr->opcode;
		apm->result.status = 0;
		rsp = data->payload;
		graph_id = hdr->token & APM_MMAP_TOKEN_GID_MASK;
		is_pos_buf = hdr->token & APM_MMAP_TOKEN_MAP_TYPE_POS_BUF;

		info = idr_find(&apm->graph_info_idr, graph_id);
		if (info) {
			if (is_pos_buf)
				info->pos_buf_mem_map_handle = rsp->mem_map_handle;
			else
				info->mem_map_handle = rsp->mem_map_handle;
		} else {
			dev_err(dev, "Error (%d) Processing 0x%08x cmd\n", result->status,
				result->opcode);
		}

		wake_up(&apm->wait);
		break;
	default:
		break;
	}

	return 0;
}

#ifdef CONFIG_OF
static const struct of_device_id apm_device_id[]  = {
	{ .compatible = "qcom,q6apm" },
	{},
};
MODULE_DEVICE_TABLE(of, apm_device_id);
#endif

static gpr_driver_t apm_driver = {
	.probe = apm_probe,
	.remove = apm_remove,
	.gpr_callback = apm_callback,
	.driver = {
		.name = "qcom-apm",
		.of_match_table = of_match_ptr(apm_device_id),
	},
};

module_gpr_driver(apm_driver);
MODULE_DESCRIPTION("Audio Process Manager");
MODULE_LICENSE("GPL");
