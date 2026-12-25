// SPDX-License-Identifier: GPL-2.0-only
//
// fs19xx.c -- Driver for the FourSemi FS19xx smart speaker amplifier
//
// Register sequences and the preset file layout follow the FourSemi GPL
// driver published in MiCode/vendor_qcom_opensource_audio-kernel
// (asoc/codecs/fs19xx, Copyright (C) Fourier Semiconductor Inc.).
//
// Local PLL/thermal checks do not establish complete transducer protection.
// The optional protected profile also requires the calibrated AudioReach VI
// graph before DAC unmute. The existing conservative gain ceiling is retained.

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/capability.h>
#include <linux/cleanup.h>
#include <linux/crc16.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/log2.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/overflow.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/uke-fs19xx-guard.h>

#define FS19XX_DEFAULT_FW_NAME		"qcom/uke/audio/fs19xx.fsm"

#define FS19XX_REG_STATUS		0x00
#define FS19XX_STATUS_PLLS		BIT(1)
#define FS19XX_REG_CHIPID		0x03
#define FS19XX_CHIPID_FS19XX		0x29
#define FS19XX_REG_REVID		0x04
#define FS19XX_REG_DIGSTAT		0x06
#define FS19XX_DIGSTAT_ADC_RUN		BIT(0)
#define FS19XX_DIGSTAT_DAC_RUN		BIT(1)
#define FS19XX_REG_OTPACC		0x0b
#define FS19XX_OTPACC_KEY		0xca91
#define FS19XX_REG_CHIPINI		0x0e
#define FS19XX_REG_PWRCTRL		0x10
#define FS19XX_PWRCTRL_RUN		0x0000
#define FS19XX_PWRCTRL_PWDN		0x0001
#define FS19XX_PWRCTRL_RESET		0x0002
#define FS19XX_REG_SYSCTRL		0x11
#define FS19XX_SYSCTRL_ALL_ON		0x00ef
#define FS19XX_REG_SPKCOEF		0x14
#define FS19XX_REG_VOLCTRL		0x16
#define FS19XX_REG_I2SCTRL		0x17
#define FS19XX_I2SCTRL_SR		GENMASK(15, 12)
#define FS19XX_I2SCTRL_DOE		BIT(11)
#define FS19XX_I2SCTRL_CHS12		GENMASK(4, 3)
#define FS19XX_I2SSR_48000		0x9
#define FS19XX_REG_DACCTRL		0x30
#define FS19XX_DACCTRL_MUTE		0x0310
#define FS19XX_DACCTRL_RUN		0x0210
#define FS19XX_DACCTRL_MUTE_BIT		BIT(8)
#define FS19XX_REG_TSCTRL		0x4c
#define FS19XX_TSCTRL_TSEN		BIT(3)
#define FS19XX_REG_PLLCTRL1		0xa1
#define FS19XX_REG_PLLCTRL2		0xa2
#define FS19XX_REG_PLLCTRL3		0xa3
#define FS19XX_REG_MAX			0xff

#define FS19XX_CHIPINI_DONE_A		0x0003
#define FS19XX_CHIPINI_DONE_B		0x0300
#define FS19XX_RESET_RETRIES		5

/* The graph sends four 32-bit slots at 48 kHz: BCLK = 6.144 MHz. */
#define FS19XX_RATE			48000
#define FS19XX_SLOT_WIDTH		32
#define FS19XX_SLOTS			4
#define FS19XX_BCLK			(FS19XX_RATE * FS19XX_SLOT_WIDTH * FS19XX_SLOTS)
#define FS19XX_PLL_C1			0x0260
#define FS19XX_PLL_C2			0x0540
#define FS19XX_PLL_C3			0x0018

#define FS19XX_VOL_DEFAULT		0xdf	/* Native conservative ceiling, -12 dB */
#define FS19XX_VOL_UKE_OEM		243

#define FS19XX_LOCK_POLL_MS		10
#define FS19XX_LOCK_POLL_COUNT		200
#define FS19XX_UNMUTE_DELAY_MS		30
/* Diagnostic polling only; this is not a transducer protection deadline. */
#define FS19XX_HEALTH_POLL_MS		250
/* APM waits 5s. Muted STOP fallback must outlive that bounded command wait. */
#define FS19XX_STOP_DRAIN_MS		6000

/* Preset file layout; all integers are little endian. */
#define FS19XX_SCENE_MUSIC		BIT(0)
#define FS19XX_SCENE_COMMON		0xffff
#define FS19XX_DSC_SPK_INFO		1
#define FS19XX_DSC_REG_COMMON		2
#define FS19XX_DSC_REG_SCENES		3
#define FS19XX_INFO_TEMPR_COEF		1
#define FS19XX_INFO_POSITION		16
#define FS19XX_PRESET_VER_VALID		BIT(15)

struct fs19xx_preset_header {
	__le16 version;
	char customer[8];
	char project[8];
	__le32 date;
	__le16 size;
	__le16 crc16;
	__le16 ndev;
} __packed;

struct fs19xx_index {
	__le16 offset;
	__le16 type;
} __packed;

struct fs19xx_dev_list {
	__le16 preset_ver;
	char project[8];
	char customer[8];
	__le32 date;
	__le16 data_len;
	__le16 crc16;
	__le16 len;
	__le16 bus;
	__le16 addr;
	__le16 dev_type;
	__le16 npreset;
	__le16 reg_scenes;
	__le16 eq_scenes;
	struct fs19xx_index index[];
} __packed;

/* addr:8 pos:4 len:4, then a 16-bit value. pos 15 with len > 0 is a pseudo-op. */
struct fs19xx_reg_unit {
	__le16 ctrl;
	__le16 value;
} __packed;

struct fs19xx_scene_unit {
	__le16 scene;
	struct fs19xx_reg_unit reg;
} __packed;

#define FS19XX_UNIT_ADDR		GENMASK(7, 0)
#define FS19XX_UNIT_POS			GENMASK(11, 8)
#define FS19XX_UNIT_LEN			GENMASK(15, 12)
#define FS19XX_OP_DELAY			1
#define FS19XX_OP_WAIT			2
#define FS19XX_WAIT_VAL			GENMASK(7, 0)
#define FS19XX_WAIT_POS			GENMASK(11, 8)
#define FS19XX_WAIT_LEN			GENMASK(15, 12)
#define FS19XX_WAIT_TRIES		35
#define FS19XX_MAX_DELAY_MS		100

struct fs19xx_priv {
	struct i2c_client *i2c;
	struct device *dev;
	struct regmap *regmap;
	struct gpio_desc *gpio_reset;
	struct mutex lock;
	struct delayed_work unmute_work;

	/* Parsed view into @preset; NULL when no usable preset is loaded. */
	u8 *preset;
	size_t preset_size;
	const struct fs19xx_reg_unit *common;
	unsigned int ncommon;
	const struct fs19xx_scene_unit *scenes;
	unsigned int nscenes;
	u16 tcoef;
	u16 position;

	unsigned int volume;
	unsigned int volume_limit;
	unsigned int rotation;
	unsigned int pll_polls;
	bool powered;
	bool unmuted;
	bool draining;
	unsigned long stop_deadline;
	bool speaker_enabled;
	bool stream_active;
	bool suspended;
	bool removing;
	bool require_protection;
	struct notifier_block protection_listener;
};

/* Registers that are read-modify-written must be read twice to be trusted. */
static int fs19xx_read_stable(struct fs19xx_priv *fs19xx, unsigned int reg,
			      unsigned int *val)
{
	unsigned int prev = 0, cur = 0;
	int ret, i;

	for (i = 0; i < 5; i++) {
		ret = regmap_read(fs19xx->regmap, reg, &cur);
		if (ret)
			return ret;
		if (i && cur == prev) {
			*val = cur;
			return 0;
		}
		prev = cur;
	}
	return -EIO;
}

static int fs19xx_apply_unit(struct fs19xx_priv *fs19xx,
			     const struct fs19xx_reg_unit *unit)
{
	u16 ctrl = le16_to_cpu(unit->ctrl);
	u16 value = le16_to_cpu(unit->value);
	unsigned int addr = FIELD_GET(FS19XX_UNIT_ADDR, ctrl);
	unsigned int pos = FIELD_GET(FS19XX_UNIT_POS, ctrl);
	unsigned int len = FIELD_GET(FS19XX_UNIT_LEN, ctrl);
	unsigned int cur, mask, tries;
	int ret;

	if (pos == 0xf && len > 0) {
		switch (len) {
		case FS19XX_OP_DELAY:
			if (value > FS19XX_MAX_DELAY_MS)
				return -EINVAL;
			msleep(value);
			return 0;
		case FS19XX_OP_WAIT: {
			unsigned int wlen = FIELD_GET(FS19XX_WAIT_LEN, value);
			unsigned int wpos = FIELD_GET(FS19XX_WAIT_POS, value);
			unsigned int want = FIELD_GET(FS19XX_WAIT_VAL, value);

			if (wlen >= 8)
				return -EINVAL;
			mask = (1U << (wlen + 1)) - 1;
			for (tries = 0; tries < FS19XX_WAIT_TRIES; tries++) {
				usleep_range(1000, 1500);
				ret = fs19xx_read_stable(fs19xx, addr, &cur);
				if (ret)
					return ret;
				if (((cur >> wpos) & mask) == want)
					return 0;
			}
			dev_dbg(fs19xx->dev, "wait on reg 0x%02x timed out\n", addr);
			return -ETIMEDOUT;
		}
		default:
			return -EINVAL;
		}
	}

	if (pos + len >= 16)
		return -EINVAL;
	if (pos == 0 && len == 15) {
		cur = value;
	} else {
		/* The OEM driver keeps the mask in 16 bits; match that. */
		mask = (((1U << (len + 1)) - 1) << pos) & 0xffff;
		ret = fs19xx_read_stable(fs19xx, addr, &cur);
		if (ret)
			return ret;
		cur = (cur & ~mask) | (((unsigned int)value << pos) & mask);
	}
	/* Preset tables cannot bypass the runtime unmute gate or volume ceiling. */
	if (addr == FS19XX_REG_DACCTRL)
		cur |= FS19XX_DACCTRL_MUTE_BIT;
	if (addr == FS19XX_REG_VOLCTRL && (cur >> 8) > FS19XX_VOL_DEFAULT)
		cur = (FS19XX_VOL_DEFAULT << 8) | (cur & 0xff);
	return regmap_write(fs19xx->regmap, addr, cur);
}

static int fs19xx_write_tables(struct fs19xx_priv *fs19xx)
{
	unsigned int i;
	int ret;

	for (i = 0; i < fs19xx->ncommon; i++) {
		ret = fs19xx_apply_unit(fs19xx, &fs19xx->common[i]);
		if (ret)
			return ret;
	}
	for (i = 0; i < fs19xx->nscenes; i++) {
		if (!(le16_to_cpu(fs19xx->scenes[i].scene) & FS19XX_SCENE_MUSIC))
			continue;
		ret = fs19xx_apply_unit(fs19xx, &fs19xx->scenes[i].reg);
		if (ret)
			return ret;
	}
	return 0;
}

static int fs19xx_reset_chip(struct fs19xx_priv *fs19xx)
{
	unsigned int val = 0;
	int i, ret;

	if (fs19xx->gpio_reset) {
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 1);
		msleep(10);
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 0);
		msleep(1);
	}

	for (i = 0; i < FS19XX_RESET_RETRIES; i++) {
		regmap_write(fs19xx->regmap, FS19XX_REG_PWRCTRL, FS19XX_PWRCTRL_RESET);
		regmap_read(fs19xx->regmap, FS19XX_REG_PWRCTRL, &val);
		msleep(15);
		ret = regmap_write(fs19xx->regmap, FS19XX_REG_PWRCTRL, FS19XX_PWRCTRL_PWDN);
		if (ret)
			return ret;
		if (regmap_read(fs19xx->regmap, FS19XX_REG_CHIPINI, &val))
			continue;
		if (val == FS19XX_CHIPINI_DONE_A || val == FS19XX_CHIPINI_DONE_B)
			return 0;
	}
	return -ETIMEDOUT;
}

/* Leaves the amplifier configured, muted and powered down. */
static int fs19xx_chip_init(struct fs19xx_priv *fs19xx)
{
	int ret;

	ret = fs19xx_reset_chip(fs19xx);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_SPKCOEF, fs19xx->tcoef << 1);
	if (ret)
		return ret;
	ret = fs19xx_write_tables(fs19xx);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_DACCTRL, FS19XX_DACCTRL_MUTE);
	if (ret)
		return ret;
	msleep(10);
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_PWRCTRL, FS19XX_PWRCTRL_PWDN);
	if (ret)
		return ret;
	return regmap_write(fs19xx->regmap, FS19XX_REG_SYSCTRL, 0);
}

static int fs19xx_set_volume_reg(struct fs19xx_priv *fs19xx, unsigned int volume)
{
	/* Enforce the ceiling at the final hardware writer, including future callers. */
	if (volume > fs19xx->volume_limit)
		return -ERANGE;
	if (volume > FS19XX_VOL_DEFAULT && !q6apm_fs19xx_configured())
		return -EACCES;
	return regmap_write(fs19xx->regmap, FS19XX_REG_VOLCTRL,
			    (volume << 8) | 0x00c0);
}

/* Rotation shares the register programmed for the protected 48 kHz link. */
static bool fs19xx_feedback_link_valid(struct fs19xx_priv *fs19xx, unsigned int value)
{
	return !fs19xx->require_protection ||
	       ((value & FS19XX_I2SCTRL_DOE) &&
		FIELD_GET(FS19XX_I2SCTRL_SR, value) == FS19XX_I2SSR_48000);
}

/* MiCode fsm_swap_channel: position bits LT/LB/RT/RB = 3/2/1/0. */
static int fs19xx_set_rotation_reg(struct fs19xx_priv *fs19xx, unsigned int rotation)
{
	static const u8 left_mask[] = { 0xc, 0x5, 0x3, 0xa };
	unsigned int value, channel;
	int ret;

	if (rotation >= ARRAY_SIZE(left_mask) ||
	    !is_power_of_2(fs19xx->position) || fs19xx->position > BIT(3))
		return -EINVAL;
	channel = fs19xx->position & left_mask[rotation] ? 1 : 2;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_I2SCTRL, &value);
	if (ret)
		return ret;
	if (!fs19xx_feedback_link_valid(fs19xx, value))
		return -EIO;
	value = (value & ~FS19XX_I2SCTRL_CHS12) |
		FIELD_PREP(FS19XX_I2SCTRL_CHS12, channel);
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_I2SCTRL, value);
	if (ret)
		return ret;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_I2SCTRL, &value);
	if (ret)
		return ret;
	if (!fs19xx_feedback_link_valid(fs19xx, value))
		return -EIO;
	return FIELD_GET(FS19XX_I2SCTRL_CHS12, value) == channel ? 0 : -EIO;
}

/* Everything except the DAC unmute and thermal sensing; DAC stays muted. */
static int fs19xx_chip_start(struct fs19xx_priv *fs19xx)
{
	unsigned int i2sctrl;
	int ret;

	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_I2SCTRL, &i2sctrl);
	if (ret)
		return ret;
	i2sctrl &= ~FS19XX_I2SCTRL_SR;
	i2sctrl |= FIELD_PREP(FS19XX_I2SCTRL_SR, FS19XX_I2SSR_48000) |
		   FS19XX_I2SCTRL_DOE;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_I2SCTRL, i2sctrl);
	if (ret)
		return ret;
	ret = fs19xx_set_rotation_reg(fs19xx, fs19xx->rotation);
	if (ret)
		return ret;

	/* The PLL registers sit behind the OTP access key. */
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_OTPACC, FS19XX_OTPACC_KEY);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_PLLCTRL1, FS19XX_PLL_C1);
	if (!ret)
		ret = regmap_write(fs19xx->regmap, FS19XX_REG_PLLCTRL2, FS19XX_PLL_C2);
	if (!ret)
		ret = regmap_write(fs19xx->regmap, FS19XX_REG_PLLCTRL3, FS19XX_PLL_C3);
	if (ret)
		regmap_write(fs19xx->regmap, FS19XX_REG_OTPACC, 0);
	else
		ret = regmap_write(fs19xx->regmap, FS19XX_REG_OTPACC, 0);
	if (ret)
		return ret;

	ret = regmap_write(fs19xx->regmap, FS19XX_REG_SYSCTRL, FS19XX_SYSCTRL_ALL_ON);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_PWRCTRL, FS19XX_PWRCTRL_RUN);
	if (ret)
		return ret;
	ret = fs19xx_set_volume_reg(fs19xx, fs19xx->volume);
	if (ret)
		return ret;
	return regmap_write(fs19xx->regmap, FS19XX_REG_DACCTRL, FS19XX_DACCTRL_MUTE);
}

static void fs19xx_chip_stop(struct fs19xx_priv *fs19xx)
{
	if (regmap_write(fs19xx->regmap, FS19XX_REG_DACCTRL, FS19XX_DACCTRL_MUTE) &&
	    fs19xx->gpio_reset)
		goto reset;
	msleep(10);
	if (regmap_write(fs19xx->regmap, FS19XX_REG_PWRCTRL, FS19XX_PWRCTRL_PWDN) &&
	    fs19xx->gpio_reset)
		goto reset;
	regmap_write(fs19xx->regmap, FS19XX_REG_SYSCTRL, 0);
reset:
	/* A failed bus transfer must not delay the hardware reset with more I/O. */
	if (fs19xx->gpio_reset)
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 1);
}

static int fs19xx_check_health(struct fs19xx_priv *fs19xx, bool running)
{
	unsigned int value;
	int ret;

	if (fs19xx->require_protection && !q6apm_fs19xx_running())
		return -ENODATA;
	ret = regmap_read(fs19xx->regmap, FS19XX_REG_STATUS, &value);
	if (ret)
		return ret;
	if (!(value & FS19XX_STATUS_PLLS))
		return -ENOLINK;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_TSCTRL, &value);
	if (ret)
		return ret;
	if (!(value & FS19XX_TSCTRL_TSEN))
		return -EIO;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_PWRCTRL, &value);
	if (ret)
		return ret;
	if (value & FS19XX_PWRCTRL_PWDN)
		return -EIO;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_SYSCTRL, &value);
	if (ret)
		return ret;
	if ((value & FS19XX_SYSCTRL_ALL_ON) != FS19XX_SYSCTRL_ALL_ON)
		return -EIO;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_VOLCTRL, &value);
	if (ret)
		return ret;
	/* Exact Uke FS19xx gain field is bits 15:6; low reserved bits are ignored. */
	if (fs19xx->volume > fs19xx->volume_limit ||
	    (value & 0xffc0) != ((fs19xx->volume << 8) | 0x00c0))
		return -ERANGE;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_DACCTRL, &value);
	if (ret)
		return ret;
	if (!!(value & FS19XX_DACCTRL_MUTE_BIT) == running)
		return -EIO;
	if (fs19xx->require_protection && !q6apm_fs19xx_running())
		return -ENODATA;
	return 0;
}

static int fs19xx_unmute_output(struct fs19xx_priv *fs19xx)
{
	unsigned int value;
	int ret;

	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_DACCTRL, &value);
	if (ret)
		return ret;
	if (!(value & FS19XX_DACCTRL_MUTE_BIT))
		return -EIO;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_TSCTRL, &value);
	if (ret)
		return ret;
	if (!(value & FS19XX_TSCTRL_TSEN)) {
		ret = regmap_write(fs19xx->regmap, FS19XX_REG_TSCTRL,
				   value | FS19XX_TSCTRL_TSEN);
		if (ret)
			return ret;
	}
	msleep(10);
	/* Sensor readback, PLL, power, gain and guard must pass while still muted. */
	ret = fs19xx_check_health(fs19xx, false);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_DACCTRL, FS19XX_DACCTRL_RUN);
	if (ret)
		return ret;
	/* On a racing graph stop the worker must shut down immediately. */
	if (fs19xx->require_protection && !q6apm_fs19xx_running())
		return -ENODATA;
	return 0;
}

static void fs19xx_unmute_work(struct work_struct *work)
{
	struct fs19xx_priv *fs19xx = container_of(to_delayed_work(work),
						  struct fs19xx_priv, unmute_work);
	unsigned int status;
	int ret;

	guard(mutex)(&fs19xx->lock);

	if (!fs19xx->powered)
		return;
	if (fs19xx->draining) {
		unsigned long now = jiffies;

		/* DAC mute was read back before arming this finite STOP window.
		 * A pending health worker may run before its timer is moved.
		 * Never unmute or spend the startup PLL budget while draining.
		 */
		if (fs19xx->require_protection && q6apm_fs19xx_configured() &&
		    time_before(now, fs19xx->stop_deadline)) {
			mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
					 fs19xx->stop_deadline - now);
			return;
		}
		ret = -ENODATA;
		goto stop;
	}
	if (fs19xx->require_protection && !q6apm_fs19xx_running()) {
		if (!fs19xx->unmuted && q6apm_fs19xx_configured() &&
		    ++fs19xx->pll_polls < FS19XX_LOCK_POLL_COUNT) {
			mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
					 msecs_to_jiffies(FS19XX_LOCK_POLL_MS));
			return;
		}
		ret = -ENODATA;
		goto stop;
	}
	if (fs19xx->unmuted) {
		ret = fs19xx_check_health(fs19xx, true);
		if (ret)
			goto stop;
		goto monitor;
	}
	ret = regmap_read(fs19xx->regmap, FS19XX_REG_STATUS, &status);
	if (ret)
		goto stop;
	if (!(status & FS19XX_STATUS_PLLS)) {
		if (++fs19xx->pll_polls < FS19XX_LOCK_POLL_COUNT) {
			mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
					 msecs_to_jiffies(FS19XX_LOCK_POLL_MS));
			return;
		}
		ret = -ETIMEDOUT;
		goto stop;
	}
	ret = fs19xx_unmute_output(fs19xx);
	if (ret)
		goto stop;
	fs19xx->unmuted = true;
monitor:
	mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
			 msecs_to_jiffies(FS19XX_HEALTH_POLL_MS));
	return;

stop:
	/* Atomically distinguish a healthy idle transition from a real fault. */
	if (!fs19xx->require_protection || q6apm_fs19xx_output_fault())
		dev_err(fs19xx->dev, "output health failed: %d; amplifier reset\n", ret);
	fs19xx->powered = false;
	fs19xx->unmuted = false;
	fs19xx->draining = false;
	fs19xx_chip_stop(fs19xx);
}

static int fs19xx_power_on(struct fs19xx_priv *fs19xx)
{
	int ret;

	if (fs19xx->removing || !fs19xx->preset)
		return -ENODEV;
	if (fs19xx->suspended)
		return -EBUSY;
	if (fs19xx->require_protection && !q6apm_fs19xx_configured())
		return -ENODATA;
	if (fs19xx->draining)
		return -EBUSY;
	if (fs19xx->powered)
		return 0;

	ret = fs19xx_chip_init(fs19xx);
	if (!ret)
		ret = fs19xx_chip_start(fs19xx);
	if (ret) {
		dev_err(fs19xx->dev, "power on failed: %d\n", ret);
		if (fs19xx->require_protection)
			q6apm_fs19xx_fault();
		fs19xx_chip_stop(fs19xx);
		return ret;
	}
	fs19xx->powered = true;
	fs19xx->unmuted = false;
	fs19xx->pll_polls = 0;
	mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
			 msecs_to_jiffies(FS19XX_UNMUTE_DELAY_MS));
	return 0;
}

static void fs19xx_power_off(struct fs19xx_priv *fs19xx)
{
	/* The worker checks powered under this lock; never drop it during stop. */
	cancel_delayed_work(&fs19xx->unmute_work);
	fs19xx->draining = false;
	if (!fs19xx->powered)
		return;
	fs19xx->powered = false;
	fs19xx->unmuted = false;
	fs19xx_chip_stop(fs19xx);
}

#include "uke-fs19xx-muted-stop.h"

static int fs19xx_protection_event(struct notifier_block *listener,
				 unsigned long mode, void *unused)
{
	struct fs19xx_priv *fs19xx = container_of(listener, struct fs19xx_priv, protection_listener);
	int ret = 0;
	guard(mutex)(&fs19xx->lock);
	if (mode == 1)
		ret = fs19xx_mute_transport(fs19xx);
	else if (mode != 2)
		fs19xx_power_off(fs19xx);
	else if (fs19xx->stream_active && fs19xx->speaker_enabled &&
		 !fs19xx->suspended && !fs19xx->removing)
		ret = fs19xx_power_on(fs19xx);
	return notifier_from_errno(ret);
}

static void fs19xx_unregister_protection(void *context)
{
	struct fs19xx_priv *fs19xx = context;
	q6apm_fs19xx_unregister(&fs19xx->protection_listener, fs19xx->position);
}

static int fs19xx_dai_startup(struct snd_pcm_substream *substream,
			      struct snd_soc_dai *dai)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(dai->component);

	if (!fs19xx->preset) {
		dev_err_once(fs19xx->dev, "amplifier or preset unavailable\n");
		return -ENODEV;
	}
	return 0;
}

static int fs19xx_dai_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params,
				struct snd_soc_dai *dai)
{
	/* Sample width is the DSP's choice; the 4 x 32-bit TDM frame fixes BCLK. */
	if (params_rate(params) != FS19XX_RATE ||
	    params_channels(params) != FS19XX_SLOTS)
		return -EINVAL;
	return 0;
}

static int fs19xx_dai_mute(struct snd_soc_dai *dai, int mute, int stream)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(dai->component);
	int ret = 0;

	guard(mutex)(&fs19xx->lock);

	if (!mute && (fs19xx->removing || fs19xx->suspended))
		return fs19xx->removing ? -ENODEV : -EBUSY;
	fs19xx->stream_active = !mute;
	if (mute)
		fs19xx_power_off(fs19xx);
	else if (fs19xx->speaker_enabled)
		ret = fs19xx_power_on(fs19xx);
	if (ret)
		fs19xx->stream_active = false;
	return ret;
}

static void fs19xx_dai_shutdown(struct snd_pcm_substream *substream,
				struct snd_soc_dai *dai)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(dai->component);

	guard(mutex)(&fs19xx->lock);
	fs19xx->stream_active = false;
	fs19xx_power_off(fs19xx);
}

static const struct snd_soc_dai_ops fs19xx_dai_ops = {
	.startup	= fs19xx_dai_startup,
	.shutdown	= fs19xx_dai_shutdown,
	.hw_params	= fs19xx_dai_hw_params,
	.mute_stream	= fs19xx_dai_mute,
	.no_capture_mute = 1,
};

static struct snd_soc_dai_driver fs19xx_dai = {
	.name = "fs19xx-aif",
	.playback = {
		.stream_name = "AIF Playback",
		.channels_min = 1,
		.channels_max = FS19XX_SLOTS,
		.rates = SNDRV_PCM_RATE_48000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE |
			   SNDRV_PCM_FMTBIT_S32_LE,
	},
	.ops = &fs19xx_dai_ops,
};

static int fs19xx_volume_info(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_info *uinfo)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);

	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = fs19xx->volume_limit;
	return 0;
}

static int fs19xx_volume_get(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);

	guard(mutex)(&fs19xx->lock);
	ucontrol->value.integer.value[0] = fs19xx->volume;
	return 0;
}

static int fs19xx_volume_put(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);
	unsigned long val = ucontrol->value.integer.value[0];
	int ret = 0;

	if (val > fs19xx->volume_limit)
		return -EINVAL;

	guard(mutex)(&fs19xx->lock);

	if (val == fs19xx->volume)
		return 0;
	if (fs19xx->powered)
		ret = fs19xx_set_volume_reg(fs19xx, val);
	if (ret) {
		/* A failed write leaves the effective gain uncertain; stop immediately. */
		if (fs19xx->require_protection)
			q6apm_fs19xx_fault();
		fs19xx_power_off(fs19xx);
		return ret;
	}
	fs19xx->volume = val;
	return 1;
}

static int fs19xx_enable_get(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);

	guard(mutex)(&fs19xx->lock);
	ucontrol->value.integer.value[0] = fs19xx->speaker_enabled;
	return 0;
}

static int fs19xx_enable_put(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);
	bool enable = ucontrol->value.integer.value[0];
	int ret;

	if (ucontrol->value.integer.value[0] < 0 ||
	    ucontrol->value.integer.value[0] > 1)
		return -EINVAL;

	guard(mutex)(&fs19xx->lock);

	if (fs19xx->removing)
		return -ENODEV;
	if (enable == fs19xx->speaker_enabled)
		return 0;
	if (enable && fs19xx->stream_active && !fs19xx->suspended) {
		ret = fs19xx_power_on(fs19xx);
		if (ret)
			return ret;
	}
	fs19xx->speaker_enabled = enable;
	if (!enable)
		fs19xx_power_off(fs19xx);
	return 1;
}

/*
 * The amplifier output stays disabled until user space enables it. This
 * keeps an unqualified preset from driving the speakers on its own.
 */
static const char * const fs19xx_rotation_text[] = { "0", "90", "180", "270" };
static SOC_ENUM_SINGLE_EXT_DECL(fs19xx_rotation_enum, fs19xx_rotation_text);

static int fs19xx_rotation_get(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(snd_kcontrol_chip(kcontrol));

	guard(mutex)(&fs19xx->lock);
	ucontrol->value.enumerated.item[0] = fs19xx->rotation;
	return 0;
}

static int fs19xx_rotation_put(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(snd_kcontrol_chip(kcontrol));
	unsigned int rotation = ucontrol->value.enumerated.item[0];
	int ret;

	if (rotation >= ARRAY_SIZE(fs19xx_rotation_text))
		return -EINVAL;
	guard(mutex)(&fs19xx->lock);
	if (fs19xx->removing || !fs19xx->preset)
		return -ENODEV;
	if (rotation == fs19xx->rotation)
		return 0;
	if (fs19xx->powered) {
		ret = fs19xx_set_rotation_reg(fs19xx, rotation);
		if (ret) {
			if (fs19xx->require_protection)
				q6apm_fs19xx_fault();
			fs19xx_power_off(fs19xx);
			return ret;
		}
	}
	fs19xx->rotation = rotation;
	return 1;
}

static int fs19xx_feedback_status_info(struct snd_kcontrol *kcontrol,
				      struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_BOOLEAN;
	uinfo->count = 4;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = 1;
	return 0;
}

static int fs19xx_feedback_status_get(struct snd_kcontrol *kcontrol,
				     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);
	long *values = ucontrol->value.integer.value;
	unsigned int digital, interface;
	int ret;

	memset(values, 0, 4 * sizeof(*values));
	if (!capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs19xx->lock);
	if (!fs19xx->require_protection || !fs19xx->stream_active ||
	    !fs19xx->powered || !fs19xx->unmuted || fs19xx->draining ||
	    fs19xx->suspended || fs19xx->removing || !q6apm_fs19xx_running())
		return 0;

	ret = regmap_read(fs19xx->regmap, FS19XX_REG_DIGSTAT, &digital);
	if (ret)
		return ret;
	if (!q6apm_fs19xx_running())
		return 0;
	ret = regmap_read(fs19xx->regmap, FS19XX_REG_I2SCTRL, &interface);
	if (ret)
		return ret;

	/* The group can lose protection while a codec bus read sleeps. */
	if (!q6apm_fs19xx_running())
		return 0;

	/* Available, feedback ADC running, playback DAC running, data out enabled. */
	values[0] = 1;
	values[1] = !!(digital & FS19XX_DIGSTAT_ADC_RUN);
	values[2] = !!(digital & FS19XX_DIGSTAT_DAC_RUN);
	values[3] = !!(interface & FS19XX_I2SCTRL_DOE);
	return 0;
}

/* These are independent prerequisites, not permission to raise gain. */
static int fs19xx_gain_status_get(struct snd_kcontrol *kcontrol,
				   struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);
	long *status = ucontrol->value.integer.value;

	guard(mutex)(&fs19xx->lock);
	status[0] = fs19xx->volume_limit == FS19XX_VOL_UKE_OEM;
	status[1] = fs19xx->require_protection && q6apm_fs19xx_configured();
	status[2] = status[1] && q6apm_fs19xx_running();
	status[3] = status[2] && fs19xx->stream_active && fs19xx->powered &&
		    fs19xx->unmuted && !fs19xx->draining && !fs19xx->suspended &&
		    !fs19xx->removing;
	return 0;
}

static const struct snd_kcontrol_new fs19xx_controls[] = {
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Gain Qualification Status",
		.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
		.info = fs19xx_feedback_status_info,
		.get = fs19xx_gain_status_get,
	},
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Digital Volume",
		.info = fs19xx_volume_info,
		.get = fs19xx_volume_get,
		.put = fs19xx_volume_put,
	},
	SOC_SINGLE_BOOL_EXT("Speaker Switch", 0, fs19xx_enable_get, fs19xx_enable_put),
	SOC_ENUM_EXT("Speaker Rotation", fs19xx_rotation_enum,
		     fs19xx_rotation_get, fs19xx_rotation_put),
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Feedback Converter Status",
		.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
		.info = fs19xx_feedback_status_info,
		.get = fs19xx_feedback_status_get,
	},
};

static const struct snd_soc_dapm_widget fs19xx_dapm_widgets[] = {
	SND_SOC_DAPM_AIF_IN("AIF IN", "AIF Playback", 0, SND_SOC_NOPM, 0, 0),
	SND_SOC_DAPM_OUTPUT("SPK"),
};

static const struct snd_soc_dapm_route fs19xx_dapm_routes[] = {
	{ "SPK", NULL, "AIF IN" },
};

static int fs19xx_suspend(struct snd_soc_component *component)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);

	guard(mutex)(&fs19xx->lock);
	fs19xx->suspended = true;
	fs19xx->stream_active = false;
	fs19xx_power_off(fs19xx);
	return 0;
}

static int fs19xx_resume(struct snd_soc_component *component)
{
	struct fs19xx_priv *fs19xx = snd_soc_component_get_drvdata(component);

	guard(mutex)(&fs19xx->lock);
	fs19xx->suspended = false;
	return 0;
}

static const struct snd_soc_component_driver fs19xx_component = {
	.suspend		= fs19xx_suspend,
	.resume			= fs19xx_resume,
	.controls		= fs19xx_controls,
	.num_controls		= ARRAY_SIZE(fs19xx_controls),
	.dapm_widgets		= fs19xx_dapm_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(fs19xx_dapm_widgets),
	.dapm_routes		= fs19xx_dapm_routes,
	.num_dapm_routes	= ARRAY_SIZE(fs19xx_dapm_routes),
};

static const struct regmap_config fs19xx_regmap_config = {
	.reg_bits		= 8,
	.val_bits		= 16,
	.max_register		= FS19XX_REG_MAX,
	.val_format_endian	= REGMAP_ENDIAN_BIG,
	.cache_type		= REGCACHE_NONE,
};

/* Returns a pointer to @count units of @unit_size at @offset, or NULL. */
static const void *fs19xx_list_at(const u8 *base, size_t size, size_t offset,
				  size_t count, size_t unit_size)
{
	size_t bytes;

	if (check_mul_overflow(count, unit_size, &bytes))
		return NULL;
	if (offset > size || bytes > size - offset)
		return NULL;
	return base + offset;
}

static int fs19xx_find_sub(const u8 *preset, size_t dev_end, size_t dev_off,
			   const struct fs19xx_dev_list *dev, unsigned int type,
			   size_t unit_size, const void **list, unsigned int *count)
{
	size_t idx_base = dev_off + offsetof(struct fs19xx_dev_list, index);
	unsigned int nsub = le16_to_cpu(dev->len);
	size_t data_start = idx_base + nsub * sizeof(*dev->index);
	size_t off = dev_end, end = dev_end;
	const void *hdr;
	unsigned int found = nsub;
	unsigned int i;
	unsigned int n;

	for (i = 0; i < nsub; i++) {
		size_t entry = idx_base + le16_to_cpu(dev->index[i].offset);

		if (entry < data_start || entry >= dev_end)
			return -EINVAL;
		if (le16_to_cpu(dev->index[i].type) != type)
			continue;
		if (found != nsub)
			return -EINVAL;
		found = i;
		off = entry;
	}
	if (found == nsub)
		return -ENOENT;

	/* A table must fit before the next section regardless of index order. */
	for (i = 0; i < nsub; i++) {
		size_t entry = idx_base + le16_to_cpu(dev->index[i].offset);

		if (entry == off && i != found)
			return -EINVAL;
		if (entry > off && entry < end)
			end = entry;
	}
	hdr = fs19xx_list_at(preset, end, off, 1, sizeof(__le16));
	if (!hdr)
		return -EINVAL;
	n = get_unaligned_le16(hdr);
	*list = fs19xx_list_at(preset, end, off + sizeof(__le16), n, unit_size);
	if (!*list)
		return -EINVAL;
	*count = n;
	return 0;
}

/* Locates this amplifier's lists inside @copy; on success the tables point into it. */
static int fs19xx_parse_dev(struct fs19xx_priv *fs19xx, const u8 *copy, size_t fw_size,
			    unsigned int chipid)
{
	const struct fs19xx_preset_header *hdr = (const void *)copy;
	const struct fs19xx_index *index;
	const struct fs19xx_dev_list *dev = NULL;
	size_t data_start, dev_off = 0, dev_end = fw_size;
	const void *list;
	unsigned int count, ndev, i, found = 0;
	int ret;

	ndev = le16_to_cpu(hdr->ndev);
	index = fs19xx_list_at(copy, fw_size, sizeof(*hdr), ndev, sizeof(*index));
	if (!index)
		return -EINVAL;
	data_start = sizeof(*hdr) + ndev * sizeof(*index);

	for (i = 0; i < ndev; i++) {
		const struct fs19xx_dev_list *cand;
		size_t off = le16_to_cpu(index[i].offset);

		if (le16_to_cpu(index[i].type) != 0)
			continue;
		if (off < data_start)
			return -EINVAL;
		cand = fs19xx_list_at(copy, fw_size, off, 1, sizeof(*cand));
		if (!cand)
			return -EINVAL;
		if (le16_to_cpu(cand->addr) == fs19xx->i2c->addr) {
			if (dev)
				return -EINVAL;
			dev = cand;
			dev_off = off;
			found = i;
		}
	}
	if (!dev)
		return -ENOENT;

	for (i = 0; i < ndev; i++) {
		size_t off = le16_to_cpu(index[i].offset);

		if (off == dev_off && i != found)
			return -EINVAL;
		if (off > dev_off && off < dev_end)
			dev_end = off;
	}
	if (!(le16_to_cpu(dev->preset_ver) & FS19XX_PRESET_VER_VALID) ||
	    (le16_to_cpu(dev->dev_type) >> 8) != chipid)
		return -EINVAL;
	if (!fs19xx_list_at(copy, dev_end, dev_off, 1,
			    sizeof(*dev) + le16_to_cpu(dev->len) * sizeof(*dev->index)))
		return -EINVAL;

	ret = fs19xx_find_sub(copy, dev_end, dev_off, dev, FS19XX_DSC_SPK_INFO,
			      sizeof(__le16), &list, &count);
	if (ret)
		return ret;
	if (count <= FS19XX_INFO_POSITION)
		return -EINVAL;
	fs19xx->tcoef = get_unaligned_le16(list + FS19XX_INFO_TEMPR_COEF * sizeof(__le16));
	fs19xx->position = get_unaligned_le16(list + FS19XX_INFO_POSITION * sizeof(__le16));
	if (!fs19xx->tcoef || fs19xx->tcoef > 0x7fff ||
	    !is_power_of_2(fs19xx->position) ||
	    fs19xx->position > BIT(3))
		return -EINVAL;

	ret = fs19xx_find_sub(copy, dev_end, dev_off, dev, FS19XX_DSC_REG_COMMON,
			      sizeof(struct fs19xx_reg_unit), &list, &count);
	if (ret)
		return ret;
	fs19xx->common = list;
	fs19xx->ncommon = count;

	ret = fs19xx_find_sub(copy, dev_end, dev_off, dev, FS19XX_DSC_REG_SCENES,
			      sizeof(struct fs19xx_scene_unit), &list, &count);
	if (ret)
		return ret;
	fs19xx->scenes = list;
	fs19xx->nscenes = count;
	return 0;
}

static int fs19xx_parse_preset(struct fs19xx_priv *fs19xx, const u8 *fw_data,
			       size_t fw_size, unsigned int chipid)
{
	const struct fs19xx_preset_header *hdr = (const void *)fw_data;
	u8 *copy;
	int ret;

	if (fw_size < sizeof(*hdr) || le16_to_cpu(hdr->size) != fw_size)
		return -EINVAL;
	if (le16_to_cpu(hdr->crc16) !=
	    crc16(0, fw_data + offsetof(struct fs19xx_preset_header, ndev),
		  fw_size - offsetof(struct fs19xx_preset_header, ndev)))
		return -EINVAL;

	copy = devm_kmemdup(fs19xx->dev, fw_data, fw_size, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;

	ret = fs19xx_parse_dev(fs19xx, copy, fw_size, chipid);
	if (ret) {
		fs19xx->common = NULL;
		fs19xx->scenes = NULL;
		fs19xx->ncommon = fs19xx->nscenes = 0;
		devm_kfree(fs19xx->dev, copy);
		return ret;
	}

	fs19xx->preset = copy;
	fs19xx->preset_size = fw_size;
	return 0;
}

static int fs19xx_load_preset(struct fs19xx_priv *fs19xx, unsigned int chipid)
{
	const struct firmware *fw;
	const char *name = FS19XX_DEFAULT_FW_NAME;
	int ret;

	of_property_read_string(fs19xx->dev->of_node, "firmware-name", &name);

	ret = request_firmware(&fw, name, fs19xx->dev);
	if (ret) {
		dev_warn(fs19xx->dev, "preset %s unavailable (%d); speaker disabled\n",
			 name, ret);
		return ret;
	}
	ret = fs19xx_parse_preset(fs19xx, fw->data, fw->size, chipid);
	release_firmware(fw);
	if (ret)
		dev_warn(fs19xx->dev, "preset %s rejected (%d); speaker disabled\n",
			 name, ret);
	return ret;
}

static int fs19xx_detect(struct fs19xx_priv *fs19xx, unsigned int *chipid)
{
	unsigned int id, rev;
	int ret;

	/* The chip only answers on I2C once it is out of reset. */
	if (fs19xx->gpio_reset) {
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 1);
		msleep(10);
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 0);
		msleep(2);
	}
	ret = regmap_read(fs19xx->regmap, FS19XX_REG_CHIPID, &id);
	if (!ret)
		ret = regmap_read(fs19xx->regmap, FS19XX_REG_REVID, &rev);
	if (fs19xx->gpio_reset)
		gpiod_set_value_cansleep(fs19xx->gpio_reset, 1);
	if (ret)
		return ret;

	*chipid = id >> 8;
	/* FS1958 uses different gain and sample-rate encodings. */
	if (*chipid != FS19XX_CHIPID_FS19XX)
		return -ENODEV;
	dev_info(fs19xx->dev, "FS19xx id 0x%04x rev 0x%04x\n", id, rev);
	return 0;
}

static int fs19xx_i2c_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct fs19xx_priv *fs19xx;
	unsigned int chipid;
	int ret;

	fs19xx = devm_kzalloc(dev, sizeof(*fs19xx), GFP_KERNEL);
	if (!fs19xx)
		return -ENOMEM;

	fs19xx->i2c = client;
	fs19xx->dev = dev;
	fs19xx->volume = FS19XX_VOL_DEFAULT;
	fs19xx->volume_limit = FS19XX_VOL_DEFAULT;
	fs19xx->require_protection = of_property_read_bool(dev->of_node, "foursemi,require-protection");
	if (IS_ENABLED(CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN) &&
	    fs19xx->require_protection && of_machine_is_compatible("xiaomi,uke"))
		fs19xx->volume_limit = FS19XX_VOL_UKE_OEM;
	mutex_init(&fs19xx->lock);
	INIT_DELAYED_WORK(&fs19xx->unmute_work, fs19xx_unmute_work);
	i2c_set_clientdata(client, fs19xx);

	fs19xx->regmap = devm_regmap_init_i2c(client, &fs19xx_regmap_config);
	if (IS_ERR(fs19xx->regmap))
		return dev_err_probe(dev, PTR_ERR(fs19xx->regmap), "regmap init failed\n");

	/* Asserted (logical 1) holds the amplifier in reset. */
	fs19xx->gpio_reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(fs19xx->gpio_reset))
		return dev_err_probe(dev, PTR_ERR(fs19xx->gpio_reset), "reset gpio\n");
	if (fs19xx->gpio_reset && !gpiod_is_active_low(fs19xx->gpio_reset))
		return dev_err_probe(dev, -EINVAL, "reset-gpios must be GPIO_ACTIVE_LOW\n");

	ret = fs19xx_detect(fs19xx, &chipid);
	if (ret == -EPROBE_DEFER || ret == -ENXIO || ret == -EAGAIN ||
	    ret == -ETIMEDOUT)
		return dev_err_probe(dev, -EPROBE_DEFER,
				     "amplifier bus not ready\n");
	if (ret) {
		/*
		 * Keep the component so the sound card (and HDMI) still binds; this
		 * speaker then refuses to open a stream.
		 */
		dev_err(dev, "amplifier not detected (%d); speaker disabled\n", ret);
	} else {
		/* A missing preset also leaves the card usable, speaker disabled. */
		fs19xx_load_preset(fs19xx, chipid);
		if (fs19xx->preset)
			dev_info(dev, "preset loaded, position 0x%x\n", fs19xx->position);
	}

	if (fs19xx->require_protection) {
		unsigned int expected;
		switch (client->addr) {
		case 0x34: expected = 8; break;
		case 0x35: expected = 2; break;
		case 0x36: expected = 4; break;
		case 0x37: expected = 1; break;
		default: return -EINVAL;
		}
		if (!fs19xx->preset || fs19xx->position != expected)
			return dev_err_probe(dev, -EINVAL, "protected amplifier identity unavailable\n");
		fs19xx->protection_listener.notifier_call = fs19xx_protection_event;
		ret = q6apm_fs19xx_register(&fs19xx->protection_listener, fs19xx->position);
		if (ret)
			return dev_err_probe(dev, ret, "protection guard unavailable\n");
		ret = devm_add_action_or_reset(dev, fs19xx_unregister_protection, fs19xx);
		if (ret)
			return ret;
	}
	return devm_snd_soc_register_component(dev, &fs19xx_component, &fs19xx_dai, 1);
}

static void fs19xx_i2c_remove(struct i2c_client *client)
{
	struct fs19xx_priv *fs19xx = i2c_get_clientdata(client);

	mutex_lock(&fs19xx->lock);
	fs19xx->removing = true;
	fs19xx->stream_active = false;
	fs19xx_power_off(fs19xx);
	mutex_unlock(&fs19xx->lock);
	cancel_delayed_work_sync(&fs19xx->unmute_work);
}

static const struct i2c_device_id fs19xx_i2c_id[] = {
	{ .name = "fs19xx" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, fs19xx_i2c_id);

static const struct of_device_id fs19xx_of_match[] = {
	{ .compatible = "foursemi,fs19xx" },
	/* OEM device trees describe these amplifiers with the legacy name. */
	{ .compatible = "foursemi,fs16xx" },
	{ }
};
MODULE_DEVICE_TABLE(of, fs19xx_of_match);

static struct i2c_driver fs19xx_i2c_driver = {
	.driver = {
		.name = "fs19xx",
		.of_match_table = fs19xx_of_match,
	},
	.id_table = fs19xx_i2c_id,
	.probe = fs19xx_i2c_probe,
	.remove = fs19xx_i2c_remove,
	.shutdown = fs19xx_i2c_remove,
};
module_i2c_driver(fs19xx_i2c_driver);

MODULE_DESCRIPTION("FourSemi FS19xx smart amplifier driver");
MODULE_FIRMWARE(FS19XX_DEFAULT_FW_NAME);
MODULE_LICENSE("GPL");
