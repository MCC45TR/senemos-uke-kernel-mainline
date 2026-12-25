/* SPDX-License-Identifier: GPL-2.0-only */
#include <crypto/sha2.h>
#include <linux/build_bug.h>
#include <linux/firmware.h>
#include <linux/firmware/qcom/qcom_pas.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/ioport.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/sizes.h>
#include <linux/soc/qcom/mdt_loader.h>
#include <linux/string.h>

#include "uke-eva-dma.h"
#include "uke-eva-pas.h"

#define EVA_PAS_ID 26
#define EVA_PAS_SUSPEND 0
#define EVA_PAS_BASE 0x9919c000ULL
#define EVA_PAS_SIZE (SZ_4M + SZ_2M + SZ_1M)
#define EVA_FIRMWARE_NAME "evass-lt.mbn"
#define EVA_FIRMWARE_BYTES 2028136

/* Fitted monolithic image from Uke OS3.0.304.0.WOZMIXM. */
static const u8 eva_firmware_sha256[] = {
	0x38, 0x79, 0x13, 0xbf, 0x1d, 0x3f, 0x37, 0xc0,
		0x1c, 0x1c, 0x1b, 0xf5, 0x9e, 0xef, 0x61, 0xf0,
		0xda, 0x31, 0x61, 0x3c, 0x86, 0xbf, 0x49, 0xd4,
		0xac, 0x39, 0xfe, 0x19, 0x6a, 0x8c, 0x5b, 0x28,
};
static_assert(sizeof(eva_firmware_sha256) == SHA256_DIGEST_SIZE,
	      "EVA firmware SHA-256 must have 32 bytes");

int uke_eva_pas_prepare(struct uke_eva_pas *pas, struct device *dev)
{
	struct device_node *node = dev->of_node;
	struct qcom_pas_context *ctx;
	struct device_node *memory;
	struct resource carveout;
	const char *name;
	u32 id;
	int ret;

	if (pas->context)
		return -EBUSY;
	if (!of_device_is_compatible(node, "qcom,sm7675-eva") ||
	    of_property_read_u32(node, "pas-id", &id) || id != EVA_PAS_ID ||
	    of_property_read_string(node, "firmware-name", &name) ||
	    strcmp(name, EVA_FIRMWARE_NAME) ||
	    of_reserved_mem_region_count(node) != 1)
		return -EINVAL;

	memory = of_parse_phandle(node, "memory-region", 0);
	if (!memory)
		return -EINVAL;
	ret = of_device_is_available(memory) &&
	      of_property_read_bool(memory, "no-map") &&
	      !of_property_read_bool(memory, "reusable") ? 0 : -EINVAL;
	of_node_put(memory);
	if (ret)
		return ret;
	ret = of_reserved_mem_region_to_resource(node, 0, &carveout);
	if (ret)
		return ret;
	if (carveout.start != EVA_PAS_BASE || resource_size(&carveout) != EVA_PAS_SIZE)
		return -ERANGE;
	if (!qcom_pas_is_available())
		return -EPROBE_DEFER;

	ctx = devm_qcom_pas_context_alloc(dev, EVA_PAS_ID, carveout.start,
					 resource_size(&carveout));
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	pas->context = ctx;
	return 0;
}

int uke_eva_pas_stage_image(struct uke_eva_pas *pas)
{
	struct qcom_pas_context *ctx = pas->context;
	const struct firmware *fw;
	u8 digest[SHA256_DIGEST_SIZE];
	ssize_t needed;
	int ret;

	if (!ctx)
		return -EINVAL;
	if (pas->phase != UKE_EVA_PAS_READY || pas->image)
		return -EBUSY;
	if (!qcom_pas_is_available())
		return -EPROBE_DEFER;

	ret = request_firmware_direct(&fw, EVA_FIRMWARE_NAME, ctx->dev);
	if (ret)
		return ret;
	if (fw->size != EVA_FIRMWARE_BYTES) {
		ret = -EINVAL;
		goto release;
	}
	sha256(fw->data, fw->size, digest);
	if (memcmp(digest, eva_firmware_sha256, sizeof(digest))) {
		ret = -EBADMSG;
		goto release;
	}
	needed = qcom_mdt_get_size(fw);
	if (needed < 0) {
		ret = needed;
		goto release;
	}
	if (needed != EVA_PAS_SIZE) {
		ret = -ERANGE;
		goto release;
	}

	pas->image = fw;
	return 0;

release:
	release_firmware(fw);
	return ret;
}

static void eva_pas_release_image(struct uke_eva_pas *pas)
{
	if (pas->image) {
		release_firmware(pas->image);
		pas->image = NULL;
	}
}

int uke_eva_pas_start(struct uke_eva_pas *pas, struct uke_eva_dma *queues,
		      void __iomem *regs, size_t register_bytes, u64 cookie)
{
	struct qcom_pas_context *ctx = pas->context;
	int ret;

	if (!ctx || queues->eva != ctx->dev)
		return -EINVAL;
	if (pas->phase != UKE_EVA_PAS_READY)
		return -EBUSY;
	if (!pas->image)
		return -ENOENT;
	if (!qcom_pas_is_available())
		return -EPROBE_DEFER;

	ret = uke_eva_dma_publish(queues, regs, register_bytes, cookie);
	if (ret)
		return ret;

	/* The MDT helper can change secure PAS state before its final return. */
	pas->queues = queues;
	pas->phase = UKE_EVA_PAS_ATTEMPTED;
	ret = qcom_mdt_pas_load(ctx, pas->image, EVA_FIRMWARE_NAME, NULL);
	if (ret)
		goto release;

	ret = qcom_pas_prepare_and_auth_reset(ctx);
	if (!ret)
		pas->phase = UKE_EVA_PAS_AUTHENTICATED;

release:
	eva_pas_release_image(pas);
	return ret;
}

int uke_eva_pas_suspend(struct uke_eva_pas *pas)
{
	int ret;

	if (pas->phase != UKE_EVA_PAS_AUTHENTICATED || pas->suspended)
		return 0;
	if (!qcom_scm_is_available() || !qcom_pas_is_available())
		return -ENODEV;

	ret = qcom_pas_set_remote_state(EVA_PAS_SUSPEND, EVA_PAS_ID);
	if (!ret)
		pas->suspended = true;
	return ret;
}

int uke_eva_pas_stop(struct uke_eva_pas *pas, bool irqs_drained)
{
	int ret;

	if (pas->phase == UKE_EVA_PAS_READY) {
		eva_pas_release_image(pas);
		return 0;
	}
	if (pas->phase == UKE_EVA_PAS_STOP_FAILED)
		return pas->stop_error;
	if (!irqs_drained)
		return -EBUSY;
	if (pas->phase == UKE_EVA_PAS_STOPPED)
		return 0;

	ret = qcom_pas_shutdown(EVA_PAS_ID);
	if (ret) {
		pas->stop_error = ret;
		pas->phase = UKE_EVA_PAS_STOP_FAILED;
		return ret;
	}
	pas->phase = UKE_EVA_PAS_STOPPED;
	return 0;
}

int uke_eva_pas_retire(struct uke_eva_pas *pas, bool dma_idle)
{
	int ret;

	if (pas->phase == UKE_EVA_PAS_STOP_FAILED)
		return pas->stop_error;
	if (pas->phase != UKE_EVA_PAS_STOPPED || !dma_idle)
		return -EBUSY;

	ret = uke_eva_dma_release(pas->queues, true);
	if (ret)
		return ret;
	qcom_pas_metadata_release(pas->context);
	pas->queues = NULL;
	pas->phase = UKE_EVA_PAS_READY;
	pas->suspended = false;
	return 0;
}
