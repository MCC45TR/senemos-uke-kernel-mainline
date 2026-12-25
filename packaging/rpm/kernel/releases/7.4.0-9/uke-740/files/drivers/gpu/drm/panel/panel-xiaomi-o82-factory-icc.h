/* SPDX-License-Identifier: GPL-2.0-only */
/* The panel exposes a private device-local factory ICC through its device ABI. */

#define O82_ICC_MAX_SIZE (4 * 1024 * 1024)
#define O82_ICC_TAG_COUNT 128
#define O82_ICC_TAGS 132
#define O82_ICC_TAG_SIZE 12
#define O82_ICC_FOURCC(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (d))

static bool o82_factory_icc_valid(const u8 *data, size_t size)
{
	unsigned int count, end, i;
	bool perceptual = false, relative = false;

	if (size < O82_ICC_TAGS || size > O82_ICC_MAX_SIZE ||
	    get_unaligned_be32(data) != size ||
	    (data[8] != 2 && data[8] != 4) ||
	    get_unaligned_be32(data + 12) != O82_ICC_FOURCC('m', 'n', 't', 'r') ||
	    get_unaligned_be32(data + 16) != O82_ICC_FOURCC('R', 'G', 'B', ' ') ||
	    get_unaligned_be32(data + 20) != O82_ICC_FOURCC('X', 'Y', 'Z', ' ') ||
	    get_unaligned_be32(data + 36) != O82_ICC_FOURCC('a', 'c', 's', 'p'))
		return false;

	count = get_unaligned_be32(data + O82_ICC_TAG_COUNT);
	if (count > (size - O82_ICC_TAGS) / O82_ICC_TAG_SIZE || count > 64)
		return false;
	end = O82_ICC_TAGS + count * O82_ICC_TAG_SIZE;

	for (i = 0; i < count; ++i) {
		const u8 *tag = data + O82_ICC_TAGS + i * O82_ICC_TAG_SIZE;
		u32 kind = get_unaligned_be32(tag);
		u32 offset = get_unaligned_be32(tag + 4);
		u32 bytes = get_unaligned_be32(tag + 8);
		bool *present;

		if (offset & 3 || offset < end || offset > size || bytes < 8 ||
		    bytes > size - offset)
			return false;
		/* The factory profile is static. DRM owns the ambient correction. */
		if (kind == O82_ICC_FOURCC('v', 'c', 'g', 't'))
			return false;
		if (kind == O82_ICC_FOURCC('B', '2', 'A', '0'))
			present = &perceptual;
		else if (kind == O82_ICC_FOURCC('B', '2', 'A', '1'))
			present = &relative;
		else
			continue;
		if (*present || bytes < 52 ||
		    get_unaligned_be32(data + offset) != O82_ICC_FOURCC('m', 'f', 't', '2'))
			return false;
		*present = true;
	}
	return perceptual && relative;
}

static const struct {
	const char *label;
	const char *name_36;
	const char *name_42;
} o82_factory_profiles[O82_FACTORY_ICC_COUNT] = {
	[O82_FACTORY_ICC_SRGB_D65] = {
		.label = "O82 Factory sRGB D65",
		.name_36 = "qcom/sm7675/uke/o82-36-02-0a-factory-srgb-d65.icc",
		.name_42 = "qcom/sm7675/uke/o82-42-02-0b-factory-srgb-d65.icc",
	},
	[O82_FACTORY_ICC_P3_D65] = {
		.label = "O82 Factory Display P3 D65",
		.name_36 = "qcom/sm7675/uke/o82-36-02-0a-factory-p3-d65.icc",
		.name_42 = "qcom/sm7675/uke/o82-42-02-0b-factory-p3-d65.icc",
	},
};

static int o82_factory_icc_get(struct device *dev, struct o82_panel *ctx,
			       enum o82_factory_icc_kind kind)
{
	struct o82_factory_icc *icc = &ctx->factory_icc[kind];
	const struct firmware *fw;
	const char *name;
	int ret;

	if (READ_ONCE(ctx->removing))
		return -ENODEV;
	if (icc->firmware)
		return 0;
	if (icc->error && time_before(jiffies, icc->retry))
		return icc->error;

	if (ctx->profiles == o82_36_02_0a_profiles)
		name = o82_factory_profiles[kind].name_36;
	else if (ctx->profiles == o82_42_02_0b_profiles)
		name = o82_factory_profiles[kind].name_42;
	else
		return -ENODEV;
	ret = request_firmware_direct(&fw, name, dev);
	if (!ret) {
		if (o82_factory_icc_valid(fw->data, fw->size))
			icc->firmware = fw;
		else {
			release_firmware(fw);
			ret = -EINVAL;
			dev_warn_ratelimited(dev, "Rejected malformed O82 factory ICC %s\n",
					     o82_factory_profiles[kind].label);
		}
	}
	icc->error = ret;
	icc->retry = jiffies + 30 * HZ;
	return ret;
}

static ssize_t o82_factory_color_profile_show(struct device *dev, char *buf,
					      enum o82_factory_icc_kind kind)
{
	struct o82_panel *ctx = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&ctx->factory_icc_lock);
	ret = o82_factory_icc_get(dev, ctx, kind);
	mutex_unlock(&ctx->factory_icc_lock);
	return sysfs_emit(buf, "%s\n", ret ? "unavailable" : o82_factory_profiles[kind].label);
}

static ssize_t factory_color_profile_show(struct device *dev,
					  struct device_attribute *attr, char *buf)
{
	return o82_factory_color_profile_show(dev, buf, O82_FACTORY_ICC_SRGB_D65);
}
static DEVICE_ATTR_RO(factory_color_profile);

static ssize_t factory_color_profile_p3_d65_show(struct device *dev,
						 struct device_attribute *attr, char *buf)
{
	return o82_factory_color_profile_show(dev, buf, O82_FACTORY_ICC_P3_D65);
}
static DEVICE_ATTR_RO(factory_color_profile_p3_d65);

static ssize_t o82_factory_icc_read(struct device *dev, char *buf, loff_t offset,
				    size_t count, enum o82_factory_icc_kind kind)
{
	struct o82_panel *ctx = dev_get_drvdata(dev);
	const struct firmware *fw;
	ssize_t ret;

	mutex_lock(&ctx->factory_icc_lock);
	ret = o82_factory_icc_get(dev, ctx, kind);
	if (!ret) {
		fw = ctx->factory_icc[kind].firmware;
		ret = memory_read_from_buffer(buf, count, &offset, fw->data, fw->size);
	}
	mutex_unlock(&ctx->factory_icc_lock);
	return ret;
}

static ssize_t factory_icc_read(struct file *file, struct kobject *kobj,
				 const struct bin_attribute *attr, char *buf,
				 loff_t offset, size_t count)
{
	return o82_factory_icc_read(kobj_to_dev(kobj), buf, offset, count,
				    O82_FACTORY_ICC_SRGB_D65);
}
static const BIN_ATTR_RO(factory_icc, O82_ICC_MAX_SIZE);

static ssize_t factory_icc_p3_d65_read(struct file *file, struct kobject *kobj,
					const struct bin_attribute *attr, char *buf,
					loff_t offset, size_t count)
{
	return o82_factory_icc_read(kobj_to_dev(kobj), buf, offset, count,
				    O82_FACTORY_ICC_P3_D65);
}
static const BIN_ATTR_RO(factory_icc_p3_d65, O82_ICC_MAX_SIZE);

static void o82_factory_icc_fini(struct o82_panel *ctx)
{
	unsigned int i;

	mutex_lock(&ctx->factory_icc_lock);
	for (i = 0; i < O82_FACTORY_ICC_COUNT; i++) {
		release_firmware(ctx->factory_icc[i].firmware);
		ctx->factory_icc[i].firmware = NULL;
	}
	mutex_unlock(&ctx->factory_icc_lock);
}
