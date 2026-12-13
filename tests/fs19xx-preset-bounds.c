/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t __le16;
typedef uint32_t __le32;
#define __packed __attribute__((packed))
#define BIT(n) (1UL << (n))
#define le16_to_cpu(n) (n)
#define check_mul_overflow(a, b, result) __builtin_mul_overflow(a, b, result)

static bool is_power_of_2(unsigned long n)
{
	return n && !(n & (n - 1));
}

static uint16_t get_unaligned_le16(const void *value)
{
	const u8 *bytes = value;

	return bytes[0] | (bytes[1] << 8);
}

#include "preset-layout.inc"

struct i2c_client {
	unsigned int addr;
};

struct fs19xx_priv {
	struct i2c_client *i2c;
	const struct fs19xx_reg_unit *common;
	unsigned int ncommon;
	const struct fs19xx_scene_unit *scenes;
	unsigned int nscenes;
	uint16_t tcoef, position;
};

#include "preset-parser.inc"

enum {
	FIRST_DEVICE = 64,
	SECOND_DEVICE = 256,
	PRESET_SIZE = 448,
	SPEAKER_OFFSET = 32,
	COMMON_OFFSET = 72,
	SCENES_OFFSET = 96,
	OTHER_OFFSET = 116,
};

static void put_word(u8 *data, size_t index, uint16_t word)
{
	data[index] = word & 0xff;
	data[index + 1] = word >> 8;
}

static void make_device(u8 *bytes, unsigned int address, unsigned int position)
{
	struct fs19xx_dev_list *dev = (void *)bytes;
	u8 *index = bytes + offsetof(struct fs19xx_dev_list, index);

	dev->preset_ver = FS19XX_PRESET_VER_VALID;
	dev->len = 4;
	dev->addr = address;
	dev->dev_type = 0x29a1;
	dev->index[0] = (struct fs19xx_index){ SPEAKER_OFFSET, FS19XX_DSC_SPK_INFO };
	dev->index[1] = (struct fs19xx_index){ COMMON_OFFSET, FS19XX_DSC_REG_COMMON };
	dev->index[2] = (struct fs19xx_index){ SCENES_OFFSET, FS19XX_DSC_REG_SCENES };
	dev->index[3] = (struct fs19xx_index){ OTHER_OFFSET, 4 };
	put_word(index, SPEAKER_OFFSET, 17);
	put_word(index, SPEAKER_OFFSET + 2 + 2 * FS19XX_INFO_TEMPR_COEF, 1);
	put_word(index, SPEAKER_OFFSET + 2 + 2 * FS19XX_INFO_POSITION, position);
	put_word(index, COMMON_OFFSET, 1);
	put_word(index, SCENES_OFFSET, 1);
}

static void make_preset(u8 *bytes)
{
	struct fs19xx_preset_header *header = (void *)bytes;
	struct fs19xx_index *index = (void *)(header + 1);

	memset(bytes, 0, PRESET_SIZE);
	header->ndev = 2;
	index[0] = (struct fs19xx_index){ FIRST_DEVICE, 0 };
	index[1] = (struct fs19xx_index){ SECOND_DEVICE, 0 };
	make_device(bytes + FIRST_DEVICE, 0x34, 8);
	make_device(bytes + SECOND_DEVICE, 0x35, 2);
}

static int parse(const u8 *bytes, unsigned int address)
{
	struct i2c_client client = { address };
	struct fs19xx_priv codec = { .i2c = &client };

	return fs19xx_parse_dev(&codec, bytes, PRESET_SIZE, 0x29);
}

int main(void)
{
	u8 bytes[PRESET_SIZE];
	struct fs19xx_preset_header *header = (void *)bytes;
	struct fs19xx_index *index = (void *)(header + 1);
	struct fs19xx_dev_list *first = (void *)(bytes + FIRST_DEVICE);
	struct fs19xx_dev_list *second = (void *)(bytes + SECOND_DEVICE);
	struct fs19xx_index saved;
	int rejected = EXPECT_BOUNDS ? -EINVAL : 0;

	make_preset(bytes);
	assert(parse(bytes, 0x34) == 0 && parse(bytes, 0x35) == 0);
	assert(parse(bytes, 0x36) == -ENOENT);
	saved = index[0];
	index[0] = index[1];
	index[1] = saved;
	saved = first->index[0];
	first->index[0] = first->index[3];
	first->index[3] = saved;
	assert(parse(bytes, 0x34) == 0 && parse(bytes, 0x35) == 0);

	make_preset(bytes);
	put_word(bytes + FIRST_DEVICE + offsetof(struct fs19xx_dev_list, index),
		 SPEAKER_OFFSET, 20);
	assert(parse(bytes, 0x34) == rejected);
	make_preset(bytes);
	first->index[1].offset = SPEAKER_OFFSET;
	assert(parse(bytes, 0x34) == rejected);
	make_preset(bytes);
	first->index[3].type = FS19XX_DSC_SPK_INFO;
	assert(parse(bytes, 0x34) == rejected);
	make_preset(bytes);
	first->index[1].offset = (SECOND_DEVICE - FIRST_DEVICE) + COMMON_OFFSET;
	assert(parse(bytes, 0x34) == rejected);
	make_preset(bytes);
	second->addr = first->addr;
	assert(parse(bytes, 0x34) == rejected);

	puts(EXPECT_BOUNDS ? "Five invalid preset layouts were rejected." :
	     "Original parser reproduced five missing boundary checks.");
}
