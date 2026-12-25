// SPDX-License-Identifier: GPL-2.0-only
#include <crypto/sha2.h>
#include <linux/device.h>
#include <linux/dma-map-ops.h>
#include <linux/firmware.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/iommu.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/random.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "uke-eva-dma.h"
#include "uke-eva-pas.h"
#include "uke-eva-power.h"
#include "uke-eva-vpu5.h"

/* Resources declared by the fitted Xiaomi Uke CVP device tree. */
#define UKE_EVA_REG_BASE		0x0ab00000
#define UKE_EVA_FW_BASE		0x9919c000
#define UKE_EVA_FW_SIZE		(7 * SZ_1M)
#define UKE_EVA_PAS_ID		26
#define UKE_EVA_FIRST_SPI	234
#define UKE_EVA_IRQ_COUNT	2
#define UKE_EVA_TEST_WIDTH	640
#define UKE_EVA_TEST_HEIGHT	480
#define UKE_EVA_TEST_DX		16
#define UKE_EVA_TEST_DY		8
#define UKE_EVA_TEST_FRAME_BYTES	(UKE_EVA_TEST_WIDTH * UKE_EVA_TEST_HEIGHT * 3 / 2)
#define UKE_EVA_TEST_VIDEO_BYTES	(UKE_EVA_TEST_FRAME_BYTES * UKE_EVA_DME_PAIR_FRAMES)
#define UKE_EVA_TEST_VIDEO_NAME	"uke/eva-dme-park-joy.nv12"
#define UKE_EVA_DME_MATRIX_OFFSET	0x48
#define UKE_EVA_DME_DOMAIN_OFFSET	0xe0
#define UKE_EVA_DME_FLAGS_OFFSET	0xe8
#define UKE_EVA_DME_MATRIX_WORDS	9

struct sm7675_eva_dme_stats {
	u64 matrix[UKE_EVA_DME_MATRIX_WORDS];
	u32 flags;
	u32 domain_width;
	u32 domain_height;
};

struct sm7675_eva_native {
	struct uke_eva_power power;
	struct uke_eva_pas pas;
	struct uke_eva_dma dma;
	struct uke_eva_vpu5 link;
	struct mutex owner_lock;
	struct notifier_block of_guard;
	struct device_node *node;
	struct platform_device *pool;
	void __iomem *regs;
	int hfi_irq;
	int watchdog_irq;
	int init_result;
	int stop_result;
	int dme_result;
	unsigned int dme_completed;
	struct sm7675_eva_dme_stats dme_stats[UKE_EVA_DME_PAIR_FRAMES];
	bool held;
	bool link_initialized;
};

static int sm7675_eva_start(struct device *dev, struct sm7675_eva_native *eva)
{
	int ret;

	ret = uke_eva_pas_stage_image(&eva->pas);
	if (ret)
		return ret;
	ret = uke_eva_dma_prepare(&eva->dma, dev, &eva->pool->dev);
	if (ret)
		return ret;
	ret = uke_eva_vpu5_init(&eva->link, &eva->pas, &eva->dma, eva->power.xo,
			       eva->regs, SZ_1M, eva->hfi_irq, eva->watchdog_irq);
	if (ret)
		return ret;
	eva->link_initialized = true;

	ret = uke_eva_power_on(&eva->power, &eva->pas);
	if (ret)
		return ret;
	ret = uke_eva_vpu5_arm_irqs(&eva->link);
	if (ret)
		return ret;
	return uke_eva_vpu5_start(&eva->link, get_random_u64() ?: 1);
}

static int sm7675_eva_stop(struct sm7675_eva_native *eva)
{
	int suspend, ret;

	/* This owner has not shared the CDSP backing with a remote client. */
	suspend = uke_eva_pas_suspend(&eva->pas);
	if (eva->link_initialized) {
		ret = uke_eva_vpu5_disarm_irqs(&eva->link);
		if (ret)
			return ret;
	}
	if (suspend)
		return suspend;

	if (eva->pas.phase == UKE_EVA_PAS_ATTEMPTED ||
	    eva->pas.phase == UKE_EVA_PAS_AUTHENTICATED) {
		ret = uke_eva_vpu5_quiesce_cpu(&eva->link);
		if (ret)
			return ret;
	}
	ret = uke_eva_pas_stop(&eva->pas, true);
	if (ret)
		return ret;
	if (eva->pas.phase == UKE_EVA_PAS_STOPPED)
		ret = uke_eva_vpu5_retire(&eva->link);
	else
		ret = uke_eva_dma_release(&eva->dma, false);
	if (ret)
		return ret;

	ret = uke_eva_power_shutdown(&eva->power, &eva->link);
	if (!ret)
		eva->link_initialized = false;
	return ret;
}

static void sm7675_eva_finish(struct sm7675_eva_native *eva)
{
	eva->stop_result = sm7675_eva_stop(eva);
	if (!eva->stop_result) {
		eva->held = false;
		module_put(THIS_MODULE);
	}
}

static void sm7675_eva_test_images(struct uke_eva_dme_dma_pair *pair,
				   const struct uke_eva_dme_nv12_layout *layout)
{
	u8 *first = pair->images[0].source.cpu;
	u8 *second = pair->images[1].source.cpu;
	unsigned int x, y;

	memset(first, 16, layout->y_bytes);
	memset(second, 16, layout->y_bytes);
	memset(first + layout->y_bytes, 128, layout->uv_bytes);
	memset(second + layout->y_bytes, 128, layout->uv_bytes);
	for (y = 0; y < UKE_EVA_TEST_HEIGHT; y++) {
		u8 *row = first + y * layout->stride;

		for (x = 0; x < UKE_EVA_TEST_WIDTH; x++) {
			u32 shade = (x / 4 * 0x9e3779b1U) ^ (y / 4 * 0x85ebca77U);

			shade = (shade ^ (shade >> 16)) * 0x7feb352dU;
			row[x] = 16 + (shade >> 24) % 220;
		}
		if (y + UKE_EVA_TEST_DY < UKE_EVA_TEST_HEIGHT)
			memcpy(second + (y + UKE_EVA_TEST_DY) * layout->stride + UKE_EVA_TEST_DX,
			       row, UKE_EVA_TEST_WIDTH - UKE_EVA_TEST_DX);
	}
}

static void sm7675_eva_read_dme_stats(struct sm7675_eva_dme_stats *stats, const u8 *raw)
{
	unsigned int i;

	stats->flags = uke_eva_hfi_get(raw + UKE_EVA_DME_FLAGS_OFFSET);
	if (!(stats->flags & BIT(0)))
		return;
	stats->domain_width = uke_eva_hfi_get(raw + UKE_EVA_DME_DOMAIN_OFFSET);
	stats->domain_height = uke_eva_hfi_get(raw + UKE_EVA_DME_DOMAIN_OFFSET + 4);
	for (i = 0; i < ARRAY_SIZE(stats->matrix); i++) {
		const u8 *field = raw + UKE_EVA_DME_MATRIX_OFFSET + i * 8;

		stats->matrix[i] = uke_eva_hfi_get(field) |
				  (u64)uke_eva_hfi_get(field + 4) << 32;
	}
}

static int sm7675_eva_load_video(struct device *dev, void *data)
{
	/* Park Joy 1080p50 frames 0 and 3, cropped to the fitted 640x480 layout. */
	static const u8 expected[SHA256_DIGEST_SIZE] = {
		0xd3, 0xa1, 0xda, 0x52, 0x0a, 0xc7, 0x84, 0xba,
		0x95, 0x6c, 0xc5, 0xe2, 0x71, 0xae, 0x1d, 0x92,
		0x4b, 0xcb, 0xbb, 0xff, 0x20, 0x74, 0xa5, 0x4a,
		0x2f, 0xdc, 0x44, 0x03, 0xb0, 0xb3, 0xf2, 0x9b,
	};
	const struct firmware *video;
	u8 digest[SHA256_DIGEST_SIZE];
	int ret;

	ret = request_firmware_into_buf(&video, UKE_EVA_TEST_VIDEO_NAME, dev,
					data, UKE_EVA_TEST_VIDEO_BYTES);
	if (ret)
		return ret;
	if (video->size != UKE_EVA_TEST_VIDEO_BYTES || video->data != data) {
		ret = -EINVAL;
	} else {
		sha256(video->data, video->size, digest);
		if (memcmp(digest, expected, sizeof(digest)))
			ret = -EKEYREJECTED;
	}
	release_firmware(video);
	return ret;
}

static int sm7675_eva_test_dme(struct sm7675_eva_native *eva, const u8 *video)
{
	struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT];
	struct uke_eva_dme_nv12_layout layout;
	u32 cookie = get_random_u32() ?: 1;
	unsigned int i;
	u8 *config;
	int ret;

	ret = uke_eva_dme_nv12_layout(UKE_EVA_TEST_WIDTH, UKE_EVA_TEST_HEIGHT, &layout);
	if (ret)
		return ret;
	if (video && layout.total_bytes != UKE_EVA_TEST_FRAME_BYTES)
		return -EINVAL;
	config = kmalloc(UKE_EVA_DME_CONFIG_BYTES, GFP_KERNEL);
	if (!config)
		return -ENOMEM;
	ret = uke_eva_hfi_dme_config_packet(config, UKE_EVA_DME_CONFIG_BYTES, cookie,
					     0, UKE_EVA_TEST_WIDTH, UKE_EVA_TEST_HEIGHT);
	if (ret < 0)
		goto free_config;
	ret = uke_eva_vpu5_open_session(&eva->link, cookie);
	if (!ret)
		ret = uke_eva_vpu5_configure_dme(&eva->link, config, UKE_EVA_DME_CONFIG_BYTES);
free_config:
	kfree(config);
	if (ret)
		return ret;

	ret = uke_eva_dma_prepare_dme_pair(&eva->dma, layout.total_bytes);
	if (ret)
		return ret;
	if (video) {
		for (i = 0; i < ARRAY_SIZE(eva->dma.dme_pair.images); i++)
			memcpy(eva->dma.dme_pair.images[i].source.cpu,
			       video + i * layout.total_bytes, layout.total_bytes);
	} else {
		sm7675_eva_test_images(&eva->dma.dme_pair, &layout);
	}
	ret = uke_eva_vpu5_start_dme(&eva->link);
	if (ret)
		return ret;

	for (i = 0; i < ARRAY_SIZE(eva->dme_stats); i++) {
		ret = uke_eva_dma_dme_pair_frame(&eva->dma, i, buffers);
		if (!ret)
			ret = uke_eva_vpu5_submit_dme(&eva->link, buffers);
		if (ret)
			return ret;
		sm7675_eva_read_dme_stats(&eva->dme_stats[i], eva->dma.dme_pair.stats.cpu);
		eva->dme_completed++;
	}

	ret = uke_eva_vpu5_stop_dme(&eva->link);
	if (!ret)
		ret = uke_eva_vpu5_close_session(&eva->link);
	if (!ret && !(eva->dme_stats[1].flags & BIT(0)))
		ret = -ENODATA;
	return ret;
}

static ssize_t dme_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sm7675_eva_native *eva = dev_get_drvdata(dev);
	ssize_t length;
	unsigned int i, j;

	mutex_lock(&eva->owner_lock);
	length = sysfs_emit(buf, "result=%d frames=%u\n", eva->dme_result, eva->dme_completed);
	for (i = 0; i < eva->dme_completed; i++) {
		const struct sm7675_eva_dme_stats *stats = &eva->dme_stats[i];

		length += sysfs_emit_at(buf, length, "frame=%u flags=%08x domain=%ux%u",
					i, stats->flags, stats->domain_width, stats->domain_height);
		for (j = 0; j < ARRAY_SIZE(stats->matrix); j++)
			length += sysfs_emit_at(buf, length, " %016llx",
						(unsigned long long)stats->matrix[j]);
		length += sysfs_emit_at(buf, length, "\n");
	}
	mutex_unlock(&eva->owner_lock);
	return length;
}
static DEVICE_ATTR_RO(dme_status);

static ssize_t selftest_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sm7675_eva_native *eva = dev_get_drvdata(dev);
	ssize_t length;

	mutex_lock(&eva->owner_lock);
	length = sysfs_emit(buf, "init=%d stop=%d retained=%u\n",
			    eva->init_result, eva->stop_result, eva->held);
	mutex_unlock(&eva->owner_lock);
	return length;
}
static DEVICE_ATTR_RO(selftest_status);

static ssize_t selftest_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct sm7675_eva_native *eva = dev_get_drvdata(dev);
	bool test_session = sysfs_streq(buf, "run-session");
	bool test_video = sysfs_streq(buf, "run-dme-video");
	bool test_dme = test_video || sysfs_streq(buf, "run-dme-pair");
	void *video = NULL;
	int session_result = 0;
	int ret;

	mutex_lock(&eva->owner_lock);
	if (test_dme || test_session || sysfs_streq(buf, "run")) {
		if (eva->held) {
			ret = -EBUSY;
			goto unlock;
		}
		if (test_dme) {
			eva->dme_result = -EINPROGRESS;
			eva->dme_completed = 0;
			memset(eva->dme_stats, 0, sizeof(eva->dme_stats));
		}
		if (test_video) {
			video = kvmalloc(UKE_EVA_TEST_VIDEO_BYTES, GFP_KERNEL);
			if (!video) {
				ret = -ENOMEM;
				goto unlock;
			}
			ret = sm7675_eva_load_video(dev, video);
			if (ret)
				goto unlock;
		}
		if (!try_module_get(THIS_MODULE)) {
			ret = -EBUSY;
			goto unlock;
		}
		eva->held = true;
		eva->init_result = sm7675_eva_start(dev, eva);
		if (test_session && !eva->init_result)
			session_result = uke_eva_vpu5_test_session(&eva->link, get_random_u32() ?: 1);
		if (test_dme) {
			eva->dme_result = eva->init_result ?: sm7675_eva_test_dme(eva, video);
			session_result = eva->dme_result;
		}
		sm7675_eva_finish(eva);
		ret = eva->init_result ?: session_result ?: eva->stop_result;
	} else if (sysfs_streq(buf, "retry")) {
		if (eva->held)
			sm7675_eva_finish(eva);
		ret = eva->stop_result;
	} else {
		ret = -EINVAL;
	}

unlock:
	if (test_dme && eva->dme_result == -EINPROGRESS)
		eva->dme_result = ret;
	mutex_unlock(&eva->owner_lock);
	kvfree(video);
	if (ret)
		return ret < 0 ? ret : -EREMOTEIO;
	return count;
}
static DEVICE_ATTR_WO(selftest);

/*
 * IPCLite v1.0, Qualcomm synx-kernel/msm/synx/ipclite.{c,h}
 * (Qualcomm Innovation Center, Inc., GPL-2.0-only).
 * Never follow offsets from shared memory. Inspect only fixed metadata.
 */
#define EVA_IPC_BASE 0x82600000
#define EVA_IPC_PEERS 4
#define EVA_IPC_LINKS 7

struct eva_ipc_sample {
	u32 header[12];
	u32 offsets[4];
	u32 hosts;
	u32 global[5];
	u32 partitions[2];
	u32 entry[EVA_IPC_LINKS][5];
	u32 region[3];
	u32 channel[EVA_IPC_LINKS][8];
};

static int eva_ipc_header(const struct eva_ipc_sample *s)
{
	u32 sum = 0;
	int i;

	if (!s->header[1])
		return -ENODATA;
	if (s->header[1] != 1 || s->header[2] != 1 || s->header[3] ||
	    s->header[4] != 3 || s->header[5])
		return -EPROTONOSUPPORT;
	for (i = 0; i < 12; i++)
		sum ^= s->header[i];
	return sum == ~0U ? 0 : -EBADMSG;
}

static int eva_ipc_table(const struct eva_ipc_sample *s)
{
	static const u32 offsets[] = { 256, 264, 288, 296 };
	static const u32 global[] = { 4096, 131072, 3, 254, 254 };
	static const u32 peers[] = { 0, 5, 6, 7 };
	int i, j, n = 0;
	int ret = eva_ipc_header(s);

	if (ret)
		return ret;
	if (memcmp(s->offsets, offsets, sizeof(offsets)) ||
	    s->hosts != (BIT(0) | BIT(5) | BIT(6) | BIT(7)) ||
	    memcmp(s->global, global, sizeof(global)) ||
	    s->partitions[0] != EVA_IPC_LINKS || s->partitions[1] != 24)
		return -EPROTO;

	for (i = 0; i < EVA_IPC_PEERS; i++) {
		for (j = i ? i + 1 : 0; j < EVA_IPC_PEERS; j++, n++) {
			const u32 *p = s->entry[n];

			if (p[0] != 135168U + 32768U * n || p[1] != 32768 ||
			    p[2] != 3 || p[3] != peers[i] || p[4] != peers[j])
				return -EPROTO;
		}
	}
	return 0;
}

static int eva_ipc_snapshot(void __iomem *base, struct eva_ipc_sample *s)
{
	static const u32 region[] = { 255, 4096, 126976 };
	int i, ret;

	memset(s, 0, sizeof(*s));
	memcpy_fromio(s->header, base, sizeof(s->header));
	ret = eva_ipc_header(s);
	if (ret)
		return ret;
	memcpy_fromio(s->offsets, base + 48, sizeof(s->offsets));
	s->hosts = readl(base + 260);
	memcpy_fromio(s->global, base + 264, sizeof(s->global));
	memcpy_fromio(s->partitions, base + 288, sizeof(s->partitions));
	for (i = 0; i < EVA_IPC_LINKS; i++)
		memcpy_fromio(s->entry[i], base + 296 + 24 * i, sizeof(s->entry[i]));
	ret = eva_ipc_table(s);
	if (ret)
		return ret;

	memcpy_fromio(s->region, base + 4096, sizeof(s->region));
	if (memcmp(s->region, region, sizeof(region)))
		return -EPROTO;
	for (i = 0; i < EVA_IPC_LINKS; i++) {
		u32 *c = s->channel[i];

		memcpy_fromio(c, base + 135168 + 32768 * i, sizeof(s->channel[i]));
		if (c[0] != (i == 0) || c[1] != 1024 || c[2] != 3072 ||
		    c[3] != 4096 || c[4] != 8192 ||
		    c[5] != (i ? 12288 : 4096) || c[6] != 8192 ||
		    c[7] > 2)
			return -EPROTO;
	}
	return 0;
}

static bool eva_ipc_topology(struct device *dev)
{
	struct device_node *ipc __free(device_node) = of_find_node_by_path("/soc/ipclite");
	struct device_node *mem __free(device_node) = NULL;
	struct reserved_mem *region;
	u32 mapping[3], major, minor, lo, hi, hosts = 0;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !of_device_is_available(ipc) || !of_device_is_compatible(ipc, "qcom,ipclite") ||
	    of_property_read_u32(ipc, "major_version", &major) || major != 1 ||
	    of_property_read_u32(ipc, "minor_version", &minor) || minor ||
	    of_property_read_u32(ipc, "feature_mask_low", &lo) || lo != 3 ||
	    of_property_read_u32(ipc, "feature_mask_high", &hi) || hi ||
	    of_property_count_u32_elems(ipc, "memory-region") != 1 ||
	    of_property_count_u32_elems(dev->of_node, "ipclite_mappings") != 3 ||
	    of_property_read_u32_array(dev->of_node, "ipclite_mappings", mapping, 3) ||
	    mapping[0] != 0xfe500000 || mapping[1] != SZ_1M || mapping[2] != EVA_IPC_BASE)
		return false;

	for_each_available_child_of_node_scoped(ipc, peer) {
		u32 id;

		if (of_property_read_u32(peer, "qcom,remote-pid", &id) ||
		    id > 7 || (hosts & BIT(id)))
			return false;
		hosts |= BIT(id);
	}
	if (hosts != (BIT(0) | BIT(5) | BIT(6) | BIT(7)))
		return false;
	mem = of_parse_phandle(ipc, "memory-region", 0);
	if (!mem || !of_property_present(mem, "no-map") ||
	    of_property_present(mem, "reusable"))
		return false;
	region = of_reserved_mem_lookup(mem);
	return region && region->base == EVA_IPC_BASE && region->size == SZ_1M;
}

static ssize_t ipclite_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sm7675_eva_native *eva = dev_get_drvdata(dev);
	struct eva_ipc_sample first, second;
	void __iomem *base;
	int ret;

	guard(mutex)(&eva->owner_lock);
	if (eva->held || eva->link_initialized)
		return -EBUSY;
	if (!eva_ipc_topology(dev))
		return -ENODEV;

	/* No TOC initialization, FIFO access, channel kicks or clock votes. */
	base = ioremap_wc(EVA_IPC_BASE, SZ_1M);
	if (!base)
		return -ENOMEM;
	ret = eva_ipc_snapshot(base, &first);
	if (!ret) {
		rmb();
		ret = eva_ipc_snapshot(base, &second);
		if (ret || memcmp(&first, &second, sizeof(first)))
			ret = -EAGAIN;
	}
	iounmap(base);
	if (ret == -ENODATA)
		return sysfs_emit(buf, "initialized=0\n");
	if (ret)
		return ret;

	return sysfs_emit(buf, "initialized=1 apss=%u cdsp=%u cvp=%u cam=%u\n",
			  first.channel[0][7], first.channel[1][7],
			  first.channel[2][7], first.channel[3][7]);
}
static DEVICE_ATTR_ADMIN_RO(ipclite_status);

static struct attribute *sm7675_eva_attrs[] = {
	&dev_attr_selftest.attr,
	&dev_attr_selftest_status.attr,
	&dev_attr_ipclite_status.attr,
	&dev_attr_dme_status.attr,
	NULL,
};

static const struct attribute_group sm7675_eva_group = {
	.attrs = sm7675_eva_attrs,
};

static int sm7675_eva_pool_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;

	if (!dev->parent || !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !of_device_is_compatible(dev->parent->of_node, "qcom,sm7675-eva"))
		return -ENODEV;
	/*
	 * Platform core configures DMA before probe. This child is the
	 * coherent direct-DMA backing device. The EVA parent owns translation.
	 */
	if (!dev_is_dma_coherent(dev) || device_iommu_mapped(dev) ||
	    dev_dma_iommu(dev) || dev->cma_area)
		return dev_err_probe(dev, -EINVAL, "invalid EVA CDSP backing DMA device\n");
	return 0;
}

static const struct of_device_id sm7675_eva_pool_of_match[] = {
	{ .compatible = "qcom,msm-cvp,mem-cdsp" },
	{ }
};

static struct platform_driver sm7675_eva_pool_driver = {
	.probe = sm7675_eva_pool_probe,
	.driver = {
		.name = "sm7675-eva-cdsp-pool",
		.of_match_table = sm7675_eva_pool_of_match,
		.probe_type = PROBE_FORCE_SYNCHRONOUS,
		.suppress_bind_attrs = true,
	},
};

static void sm7675_eva_unregister_pool(void *data)
{
	struct platform_device *pool = data;
	struct device_node *node = of_node_get(pool->dev.of_node);

	platform_device_unregister(pool);
	of_node_clear_flag(node, OF_POPULATED);
	of_node_put(node);
}

static int sm7675_eva_create_pool(struct device *dev, struct sm7675_eva_native *eva)
{
	struct device_node *pool_node;
	int ret;

	pool_node = of_get_child_by_name(dev->of_node, "qcom,msm-cvp,mem_cdsp");
	if (!pool_node)
		return -EINVAL;
	if (!of_device_is_available(pool_node) ||
	    !of_device_is_compatible(pool_node, "qcom,msm-cvp,mem-cdsp")) {
		of_node_put(pool_node);
		return -EINVAL;
	}
	eva->pool = of_platform_device_create(pool_node, NULL, dev);
	of_node_put(pool_node);
	if (!eva->pool)
		return -ENODEV;
	ret = devm_add_action_or_reset(dev, sm7675_eva_unregister_pool, eva->pool);
	if (ret)
		return ret;
	device_lock(&eva->pool->dev);
	if (!device_is_bound(&eva->pool->dev))
		ret = -EPROBE_DEFER;
	else if (eva->pool->dev.driver != &sm7675_eva_pool_driver.driver)
		ret = -EBUSY;
	device_unlock(&eva->pool->dev);
	return ret;
}

static bool sm7675_eva_check_irqs(struct device_node *node)
{
	struct of_phandle_args irq;
	unsigned int index;
	bool valid;

	if (of_property_present(node, "interrupts-extended") ||
	    of_property_count_u32_elems(node, "interrupts") != 3 * UKE_EVA_IRQ_COUNT)
		return false;

	for (index = 0; index < UKE_EVA_IRQ_COUNT; index++) {
		if (of_irq_parse_one(node, index, &irq))
			return false;

		valid = irq.args_count == 3 && irq.args[0] == 0 &&
			irq.args[1] == UKE_EVA_FIRST_SPI + index &&
			irq.args[2] == IRQ_TYPE_LEVEL_HIGH;
		of_node_put(irq.np);
		if (!valid)
			return false;
	}

	return true;
}

static bool sm7675_eva_check_firmware(struct device_node *node)
{
	struct device_node *region;
	struct reserved_mem *mem;
	const char *firmware;
	u32 pas_id;
	bool valid;

	if (of_property_read_u32(node, "pas-id", &pas_id) || pas_id != UKE_EVA_PAS_ID ||
	    of_property_read_string(node, "cvp,firmware-name", &firmware) ||
	    strcmp(firmware, "evass-lt") ||
	    of_property_count_u32_elems(node, "memory-region") != 1)
		return false;

	region = of_parse_phandle(node, "memory-region", 0);
	if (!region)
		return false;

	mem = of_reserved_mem_lookup(region);
	valid = mem && mem->base == UKE_EVA_FW_BASE && mem->size == UKE_EVA_FW_SIZE &&
		of_property_present(region, "no-map");
	of_node_put(region);

	return valid;
}

static bool sm7675_eva_overlay_touches(const struct device_node *target,
				      struct device_node *fragment,
				      const struct device_node *owned)
{
	const struct device_node *node;

	for (node = target; node; node = node->parent)
		if (node == owned)
			return true;

	for (node = owned; node->parent && node->parent != target; node = node->parent)
		;
	if (node->parent != target)
		return false;
	if (of_property_present(fragment, "status"))
		return true;

	for_each_child_of_node_scoped(fragment, child)
		if (!strcmp(kbasename(node->full_name), kbasename(child->full_name)))
			return sm7675_eva_overlay_touches(node, child, owned);
	return false;
}

static int sm7675_eva_of_guard(struct notifier_block *nb, unsigned long action, void *arg)
{
	struct sm7675_eva_native *eva = container_of(nb, struct sm7675_eva_native, of_guard);
	struct of_overlay_notify_data *change = arg;

	if ((action == OF_OVERLAY_PRE_APPLY || action == OF_OVERLAY_PRE_REMOVE) &&
	    sm7675_eva_overlay_touches(change->target, change->overlay, eva->node))
		return notifier_from_errno(-EBUSY);
	return NOTIFY_DONE;
}

static void sm7675_eva_remove_of_guard(void *data)
{
	struct sm7675_eva_native *eva = data;

	of_overlay_notifier_unregister(&eva->of_guard);
}

static int sm7675_eva_native_probe(struct platform_device *pdev, struct resource *regs)
{
	struct device *dev = &pdev->dev;
	struct sm7675_eva_native *eva;
	int ret;

	if (of_node_check_flag(dev->of_node, OF_DYNAMIC))
		return dev_err_probe(dev, -EINVAL, "EVA requires a boot-time device node\n");

	eva = devm_kzalloc(dev, sizeof(*eva), GFP_KERNEL);
	if (!eva)
		return -ENOMEM;

	eva->regs = devm_ioremap_resource(dev, regs);
	if (IS_ERR(eva->regs))
		return PTR_ERR(eva->regs);
	ret = uke_eva_power_get(dev, &eva->power);
	if (ret)
		return dev_err_probe(dev, ret, "EVA power suppliers unavailable\n");
	ret = uke_eva_pas_prepare(&eva->pas, dev);
	if (ret)
		return dev_err_probe(dev, ret, "EVA PAS resources unavailable\n");

	eva->hfi_irq = platform_get_irq_byname(pdev, "hfi");
	if (eva->hfi_irq < 0)
		return eva->hfi_irq;
	eva->watchdog_irq = platform_get_irq_byname(pdev, "watchdog");
	if (eva->watchdog_irq < 0)
		return eva->watchdog_irq;
	if (eva->hfi_irq == eva->watchdog_irq)
		return -EINVAL;
	ret = devm_request_threaded_irq(dev, eva->hfi_irq, NULL,
					uke_eva_vpu5_hfi_thread, IRQF_ONESHOT | IRQF_NO_AUTOEN,
					dev_name(dev), &eva->link);
	if (ret)
		return dev_err_probe(dev, ret, "failed to reserve EVA HFI interrupt\n");
	ret = devm_request_irq(dev, eva->watchdog_irq, uke_eva_vpu5_watchdog,
			       IRQF_NO_AUTOEN, "uke-eva-watchdog", &eva->link);
	if (ret)
		return dev_err_probe(dev, ret, "failed to reserve EVA watchdog interrupt\n");

	ret = sm7675_eva_create_pool(dev, eva);
	if (ret)
		return dev_err_probe(dev, ret, "cannot create EVA CDSP backing device\n");

	eva->node = dev->of_node;
	mutex_init(&eva->owner_lock);
	eva->init_result = -ENODATA;
	eva->dme_result = -ENODATA;
	if (IS_ENABLED(CONFIG_OF_OVERLAY)) {
		eva->of_guard.notifier_call = sm7675_eva_of_guard;
		ret = of_overlay_notifier_register(&eva->of_guard);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(dev, sm7675_eva_remove_of_guard, eva);
		if (ret)
			return ret;
	}
	platform_set_drvdata(pdev, eva);
	return devm_device_add_group(dev, &sm7675_eva_group);
}

static int sm7675_eva_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *node = dev->of_node;
	struct resource *regs;
	bool native;

	if (!node || !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;

	native = of_device_is_compatible(node, "qcom,sm7675-eva");
	if (native != of_property_present(node, "iommus") ||
	    native != of_property_present(node, "power-domains") ||
	    of_property_present(node, "assigned-clocks"))
		return dev_err_probe(dev, -EINVAL, "unexpected EVA/CVP topology\n");

	regs = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!regs || regs->start != UKE_EVA_REG_BASE || resource_size(regs) != SZ_1M ||
	    platform_get_resource(pdev, IORESOURCE_MEM, 1))
		return dev_err_probe(dev, -EINVAL, "invalid EVA/CVP register window\n");

	if (!sm7675_eva_check_irqs(node))
		return dev_err_probe(dev, -EINVAL, "invalid EVA/CVP interrupt or firmware resources\n");

	if (native)
		return sm7675_eva_native_probe(pdev, regs);

	if (!sm7675_eva_check_firmware(node))
		return dev_err_probe(dev, -EINVAL, "invalid EVA/CVP firmware resources\n");

	if (!devm_request_mem_region(dev, regs->start, resource_size(regs), dev_name(dev)))
		return dev_err_probe(dev, -EBUSY, "EVA/CVP register window busy\n");

	dev_info(dev, "EVA/CVP control window reserved in idle state\n");
	return 0;
}

static const struct of_device_id sm7675_eva_of_match[] = {
	{ .compatible = "qcom,sm7675-eva" },
	{ .compatible = "qcom,cliffs-cvp" },
	{ }
};
MODULE_DEVICE_TABLE(of, sm7675_eva_of_match);

static int sm7675_eva_suspend(struct device *dev)
{
	struct sm7675_eva_native *eva = dev_get_drvdata(dev);
	int ret;

	if (!eva)
		return 0;
	mutex_lock(&eva->owner_lock);
	ret = eva->held ? -EBUSY : 0;
	mutex_unlock(&eva->owner_lock);
	return ret;
}
static DEFINE_SIMPLE_DEV_PM_OPS(sm7675_eva_pm_ops, sm7675_eva_suspend, NULL);

static void sm7675_eva_shutdown(struct platform_device *pdev)
{
	struct sm7675_eva_native *eva = platform_get_drvdata(pdev);

	if (!eva)
		return;
	mutex_lock(&eva->owner_lock);
	if (eva->held) {
		sm7675_eva_finish(eva);
		if (eva->stop_result)
			dev_err(&pdev->dev, "retaining EVA resources at shutdown: %d\n",
				eva->stop_result);
	}
	mutex_unlock(&eva->owner_lock);
}

static struct platform_driver sm7675_eva_driver = {
	.probe = sm7675_eva_probe,
	.shutdown = sm7675_eva_shutdown,
	.driver = {
		.name = "sm7675-eva",
		.of_match_table = sm7675_eva_of_match,
		.pm = pm_sleep_ptr(&sm7675_eva_pm_ops),
		.suppress_bind_attrs = true,
	},
};

static struct platform_driver * const sm7675_eva_drivers[] = {
	&sm7675_eva_pool_driver,
	&sm7675_eva_driver,
};

static int __init sm7675_eva_init(void)
{
	return platform_register_drivers(sm7675_eva_drivers, ARRAY_SIZE(sm7675_eva_drivers));
}
module_init(sm7675_eva_init);

static void __exit sm7675_eva_exit(void)
{
	platform_unregister_drivers(sm7675_eva_drivers, ARRAY_SIZE(sm7675_eva_drivers));
}
module_exit(sm7675_eva_exit);

MODULE_DESCRIPTION("Qualcomm SM7675 EVA/CVP resource driver for Xiaomi Uke");
MODULE_LICENSE("GPL");
