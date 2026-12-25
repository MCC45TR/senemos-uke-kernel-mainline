// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2021, Linaro Limited

#include <linux/atomic.h>
#include <linux/slab.h>
#include <linux/completion.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/of_platform.h>
#include <linux/jiffies.h>
#include <linux/spinlock.h>
#include <linux/soc/qcom/apr.h>
#include <dt-bindings/soc/qcom,gpr.h>
#include <dt-bindings/sound/qcom,q6dsp-lpass-ports.h>
#include "q6apm.h"
#include "q6prm.h"
#include "audioreach.h"

struct q6prm {
	struct device *dev;
	gpr_device_t *gdev;
	struct mutex lock;
	struct completion done;
	spinlock_t response_lock;
	u32 token;
	u32 request_opcode;
	u32 response_opcode;
	u32 param_id;
	u32 status;
	bool removing;
};

static atomic_t prm_next_token = ATOMIC_INIT(0);

#define PRM_CMD_REQUEST_HW_RSC		0x0100100F
#define PRM_CMD_RSP_REQUEST_HW_RSC	0x02001002
#define PRM_CMD_RELEASE_HW_RSC		0x01001010
#define PRM_CMD_RSP_RELEASE_HW_RSC	0x02001003
#define PARAM_ID_RSC_HW_CORE		0x08001032
#define PARAM_ID_RSC_LPASS_CORE		0x0800102B
#define PARAM_ID_RSC_AUDIO_HW_CLK	0x0800102C
#define PARAM_ID_RSC_CPU_LPR		0x08001A6E

#define LPR_CPU_SS_SLEEP_DISABLE	0x1

struct prm_cmd_request_hw_core {
	struct apm_module_param_data param_data;
	union {
		u32 hw_clk_id;
		u32 lpr_state;
	};
} __packed;

struct prm_cmd_request_rsc {
	struct apm_module_param_data param_data;
	uint32_t num_clk_id;
	struct audio_hw_clk_cfg clock_id;
} __packed;

struct prm_cmd_release_rsc {
	struct apm_module_param_data param_data;
	uint32_t num_clk_id;
	struct audio_hw_clk_rel_cfg clock_id;
} __packed;

static int q6prm_send_cmd_sync(struct q6prm *prm, struct gpr_pkt *pkt,
			     u32 rsp_opcode, u32 param_id)
{
	unsigned long flags;
	u32 token, status;
	int ret;

	mutex_lock(&prm->lock);
	if (prm->removing) {
		mutex_unlock(&prm->lock);
		return -ENODEV;
	}
	token = atomic_inc_return(&prm_next_token);
	if (!token)
		token = atomic_inc_return(&prm_next_token);
	pkt->hdr.token = token;
	reinit_completion(&prm->done);
	spin_lock_irqsave(&prm->response_lock, flags);
	prm->token = token;
	prm->request_opcode = pkt->hdr.opcode;
	prm->response_opcode = rsp_opcode;
	prm->param_id = param_id;
	prm->status = 0;
	spin_unlock_irqrestore(&prm->response_lock, flags);

	ret = gpr_send_pkt(prm->gdev, pkt);
	if (ret >= 0) {
		if (!wait_for_completion_timeout(&prm->done, 5 * HZ)) {
			dev_err(prm->dev, "CMD timeout for [%x] opcode\n", pkt->hdr.opcode);
			ret = -ETIMEDOUT;
		} else {
			ret = 0;
		}
	}

	spin_lock_irqsave(&prm->response_lock, flags);
	prm->token = 0;
	status = prm->status;
	spin_unlock_irqrestore(&prm->response_lock, flags);
	if (!ret && status) {
		dev_err(prm->dev, "DSP returned error[%x] %x\n", pkt->hdr.opcode, status);
		ret = -EINVAL;
	}
	mutex_unlock(&prm->lock);

	return ret;
}

static int q6prm_set_hw_core_req(struct device *dev, uint32_t hw_block_id, bool enable)
{
	struct q6prm *prm = dev_get_drvdata(dev->parent);
	struct apm_module_param_data *param_data;
	struct prm_cmd_request_hw_core *req;
	gpr_device_t *gdev = prm->gdev;
	uint32_t opcode, rsp_opcode;
	bool lpr_req = (hw_block_id == Q6PRM_HW_LPR_VOTE);

	if (enable) {
		opcode = PRM_CMD_REQUEST_HW_RSC;
		rsp_opcode = PRM_CMD_RSP_REQUEST_HW_RSC;
	} else {
		opcode = PRM_CMD_RELEASE_HW_RSC;
		rsp_opcode = PRM_CMD_RSP_RELEASE_HW_RSC;
	}

	struct gpr_pkt *pkt __free(kfree) =
		audioreach_alloc_cmd_pkt(sizeof(*req), opcode, 0, gdev->svc.id, GPR_PRM_MODULE_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	req = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;

	param_data = &req->param_data;

	param_data->module_instance_id = GPR_PRM_MODULE_IID;
	param_data->error_code = 0;
	param_data->param_id = lpr_req ? PARAM_ID_RSC_CPU_LPR : PARAM_ID_RSC_HW_CORE;
	param_data->param_size = sizeof(*req) - APM_MODULE_PARAM_DATA_SIZE;

	if (lpr_req)
		req->lpr_state = LPR_CPU_SS_SLEEP_DISABLE;
	else
		req->hw_clk_id = hw_block_id;

	return q6prm_send_cmd_sync(prm, pkt, rsp_opcode, param_data->param_id);
}

int q6prm_vote_lpass_core_hw(struct device *dev, uint32_t hw_block_id,
			     const char *client_name, uint32_t *client_handle)
{
	return q6prm_set_hw_core_req(dev, hw_block_id, true);

}
EXPORT_SYMBOL_GPL(q6prm_vote_lpass_core_hw);

int q6prm_unvote_lpass_core_hw(struct device *dev, uint32_t hw_block_id, uint32_t client_handle)
{
	return q6prm_set_hw_core_req(dev, hw_block_id, false);
}
EXPORT_SYMBOL_GPL(q6prm_unvote_lpass_core_hw);

static int q6prm_request_lpass_clock(struct device *dev, int clk_id, int clk_attr, int clk_root,
				     unsigned int freq)
{
	struct q6prm *prm = dev_get_drvdata(dev->parent);
	struct apm_module_param_data *param_data;
	struct prm_cmd_request_rsc *req;
	gpr_device_t *gdev = prm->gdev;

	struct gpr_pkt *pkt __free(kfree) =
		audioreach_alloc_cmd_pkt(sizeof(*req), PRM_CMD_REQUEST_HW_RSC, 0,
					 gdev->svc.id, GPR_PRM_MODULE_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	req = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;

	param_data = &req->param_data;

	param_data->module_instance_id = GPR_PRM_MODULE_IID;
	param_data->error_code = 0;
	param_data->param_id = PARAM_ID_RSC_AUDIO_HW_CLK;
	param_data->param_size = sizeof(*req) - APM_MODULE_PARAM_DATA_SIZE;

	req->num_clk_id = 1;
	req->clock_id.clock_id = clk_id;
	req->clock_id.clock_freq = freq;
	req->clock_id.clock_attri = clk_attr;
	req->clock_id.clock_root = clk_root;

	return q6prm_send_cmd_sync(prm, pkt, PRM_CMD_RSP_REQUEST_HW_RSC,
				 PARAM_ID_RSC_AUDIO_HW_CLK);
}

static int q6prm_release_lpass_clock(struct device *dev, int clk_id, int clk_attr, int clk_root,
			  unsigned int freq)
{
	struct q6prm *prm = dev_get_drvdata(dev->parent);
	struct apm_module_param_data *param_data;
	struct prm_cmd_release_rsc *rel;
	gpr_device_t *gdev = prm->gdev;

	struct gpr_pkt *pkt __free(kfree) =
		audioreach_alloc_cmd_pkt(sizeof(*rel), PRM_CMD_RELEASE_HW_RSC, 0,
					 gdev->svc.id, GPR_PRM_MODULE_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);

	rel = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;

	param_data = &rel->param_data;

	param_data->module_instance_id = GPR_PRM_MODULE_IID;
	param_data->error_code = 0;
	param_data->param_id = PARAM_ID_RSC_AUDIO_HW_CLK;
	param_data->param_size = sizeof(*rel) - APM_MODULE_PARAM_DATA_SIZE;

	rel->num_clk_id = 1;
	rel->clock_id.clock_id = clk_id;

	return q6prm_send_cmd_sync(prm, pkt, PRM_CMD_RSP_RELEASE_HW_RSC,
				 PARAM_ID_RSC_AUDIO_HW_CLK);
}

int q6prm_set_lpass_clock(struct device *dev, int clk_id, int clk_attr, int clk_root,
			  unsigned int freq)
{
	if (freq)
		return q6prm_request_lpass_clock(dev, clk_id, clk_attr, clk_root, freq);

	return q6prm_release_lpass_clock(dev, clk_id, clk_attr, clk_root, freq);
}
EXPORT_SYMBOL_GPL(q6prm_set_lpass_clock);

static int prm_callback(const struct gpr_resp_pkt *data, void *priv, int op)
{
	gpr_device_t *gdev = priv;
	struct q6prm *prm = dev_get_drvdata(&gdev->dev);
	const struct gpr_ibasic_rsp_result_t *result;
	const struct gpr_hdr *hdr = &data->hdr;
	unsigned long flags;

	if (!prm)
		return 0;

	switch (hdr->opcode) {
	case GPR_BASIC_RSP_RESULT:
	case PRM_CMD_RSP_REQUEST_HW_RSC:
	case PRM_CMD_RSP_RELEASE_HW_RSC:
		break;
	default:
		return 0;
	}
	if (!data->payload || data->payload_size < (int)sizeof(*result))
		return -EINVAL;
	result = data->payload;

	spin_lock_irqsave(&prm->response_lock, flags);
	if (!prm->token || hdr->token != prm->token)
		goto unlock;
	if (hdr->opcode == GPR_BASIC_RSP_RESULT) {
		/* A successful ACK does not replace the resource response. */
		if (result->opcode != prm->request_opcode || !result->status)
			goto unlock;
	} else if (hdr->opcode != prm->response_opcode || result->opcode != prm->param_id) {
		goto unlock;
	}
	prm->status = result->status;
	prm->token = 0;
	complete(&prm->done);
unlock:
	spin_unlock_irqrestore(&prm->response_lock, flags);

	return 0;
}

static int prm_probe(gpr_device_t *gdev)
{
	struct device *dev = &gdev->dev;
	struct q6prm *cc;

	cc = devm_kzalloc(dev, sizeof(*cc), GFP_KERNEL);
	if (!cc)
		return -ENOMEM;

	cc->dev = dev;
	cc->gdev = gdev;
	mutex_init(&cc->lock);
	spin_lock_init(&cc->response_lock);
	init_completion(&cc->done);
	dev_set_drvdata(dev, cc);

	if (!q6apm_is_adsp_ready())
		return -EPROBE_DEFER;

	return devm_of_platform_populate(dev);
}

static void prm_remove(gpr_device_t *gdev)
{
	struct q6prm *prm = dev_get_drvdata(&gdev->dev);

	devm_of_platform_depopulate(&gdev->dev);
	mutex_lock(&prm->lock);
	prm->removing = true;
	mutex_unlock(&prm->lock);
	gpr_quiesce_service(gdev);
}

#ifdef CONFIG_OF
static const struct of_device_id prm_device_id[]  = {
	{ .compatible = "qcom,q6prm" },
	{},
};
MODULE_DEVICE_TABLE(of, prm_device_id);
#endif

static gpr_driver_t prm_driver = {
	.probe = prm_probe,
	.remove = prm_remove,
	.gpr_callback = prm_callback,
	.driver = {
		.name = "qcom-prm",
		.of_match_table = of_match_ptr(prm_device_id),
	},
};

module_gpr_driver(prm_driver);
MODULE_DESCRIPTION("Q6 Proxy Resource Manager");
MODULE_LICENSE("GPL");
