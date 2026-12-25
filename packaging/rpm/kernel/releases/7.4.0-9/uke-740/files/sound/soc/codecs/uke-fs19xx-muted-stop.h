/* SPDX-License-Identifier: GPL-2.0-only */
/* Codec mutex held. Keep VI/PLL transport alive while the DSP drains STOP. */
static int fs19xx_mute_transport(struct fs19xx_priv *fs19xx)
{
	unsigned int value;
	int ret;

	if (!fs19xx->powered)
		return 0;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_DACCTRL, &value);
	if (ret)
		return ret;
	ret = regmap_write(fs19xx->regmap, FS19XX_REG_DACCTRL,
			   value | FS19XX_DACCTRL_MUTE_BIT);
	if (ret)
		return ret;
	ret = fs19xx_read_stable(fs19xx, FS19XX_REG_DACCTRL, &value);
	if (ret)
		return ret;
	if (!(value & FS19XX_DACCTRL_MUTE_BIT))
		return -EIO;
	fs19xx->unmuted = false;
	fs19xx->pll_polls = 0;
	/* Keep muted VI until STOP replies, with a separate absolute fallback.
	 * Do not reuse the 2s startup PLL polling budget for a 5s APM wait.
	 */
	fs19xx->stop_deadline = jiffies + msecs_to_jiffies(FS19XX_STOP_DRAIN_MS);
	fs19xx->draining = true;
	mod_delayed_work(system_freezable_wq, &fs19xx->unmute_work,
			 msecs_to_jiffies(FS19XX_STOP_DRAIN_MS));
	return 0;
}
