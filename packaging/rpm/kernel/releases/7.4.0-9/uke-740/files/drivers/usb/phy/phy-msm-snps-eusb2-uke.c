// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021-2023, Qualcomm Innovation Center, Inc. All rights reserved.
 * Copyright (c) 2023-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#define pr_fmt(fmt)	"eusb2_phy: %s: " fmt, __func__

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/regulator/consumer.h>
#include <linux/usb/phy.h>
#include <linux/usb/repeater.h>
#include <linux/phy/phy.h>
#include <linux/mutex.h>

/* Flag values from public Xiaomi include/linux/usb/dwc3-msm.h. */
#define PHY_HOST_MODE BIT(0)
#define EUD_SPOOF_DISCONNECT BIT(6)

#define USB_PHY_UTMI_CTRL0		(0x3c)
#define OPMODE_MASK			(0x3 << 3)
#define OPMODE_NONDRIVING		(0x1 << 3)
#define SLEEPM				BIT(0)

#define USB_PHY_UTMI_CTRL5		(0x50)
#define POR				BIT(1)

#define USB_PHY_HS_PHY_CTRL_COMMON0	(0x54)
#define PHY_ENABLE			BIT(0)
#define SIDDQ_SEL			BIT(1)
#define SIDDQ				BIT(2)
#define RETENABLEN			BIT(3)
#define FSEL				(0x7 << 4)
#define FSEL_19_2_MHZ_VAL		(0x0 << 4)
#define FSEL_38_4_MHZ_VAL		(0x4 << 4)

#define USB_PHY_CFG_CTRL_1		(0x58)
#define PHY_CFG_PLL_CPBIAS_CNTRL	(0xfe)
#define PHY_CFG_PLL_CPBIAS_CNTRL_SHIFT	(0x1)

#define USB_PHY_CFG_CTRL_2		(0x5c)
#define PHY_CFG_PLL_FB_DIV_7_0		(0xff)
#define DIV_7_0_19_2_MHZ_VAL		(0x90)
#define DIV_7_0_38_4_MHZ_VAL		(0xc8)

#define USB_PHY_CFG_CTRL_3		(0x60)
#define PHY_CFG_PLL_FB_DIV_11_8		(0xf)
#define DIV_11_8_19_2_MHZ_VAL		(0x1)
#define DIV_11_8_38_4_MHZ_VAL		(0x0)

#define PHY_CFG_PLL_REF_DIV		(0xf << 4)
#define PLL_REF_DIV_VAL			(0x0)

#define USB_PHY_HS_PHY_CTRL2		(0x64)
#define VBUSVLDEXT0			BIT(0)
#define USB2_SUSPEND_N			BIT(2)
#define USB2_SUSPEND_N_SEL		BIT(3)
#define VBUS_DET_EXT_SEL		BIT(4)

#define USB_PHY_CFG_CTRL_4		(0x68)
#define PHY_CFG_PLL_GMP_CNTRL		(0x3)
#define PHY_CFG_PLL_GMP_CNTRL_SHIFT	(0x0)
#define PHY_CFG_PLL_INT_CNTRL		(0xfc)
#define PHY_CFG_PLL_INT_CNTRL_SHIFT	(0x2)

#define USB_PHY_CFG_CTRL_5		(0x6c)
#define PHY_CFG_PLL_PROP_CNTRL		(0x1f)
#define PHY_CFG_PLL_PROP_CNTRL_SHIFT	(0x0)
#define PHY_CFG_PLL_VREF_TUNE		(0x3 << 6)
#define PHY_CFG_PLL_VREF_TUNE_SHIFT	(6)

#define USB_PHY_CFG_CTRL_6		(0x70)
#define PHY_CFG_PLL_VCO_CNTRL		(0x7)
#define PHY_CFG_PLL_VCO_CNTRL_SHIFT	(0x0)

#define USB_PHY_CFG_CTRL_7		(0x74)

#define USB_PHY_CFG_CTRL_8		(0x78)
#define PHY_CFG_TX_FSLS_VREF_TUNE	(0x3)
#define PHY_CFG_TX_FSLS_VREG_BYPASS	BIT(2)
#define PHY_CFG_TX_HS_VREF_TUNE		(0x7 << 3)
#define PHY_CFG_TX_HS_VREF_TUNE_SHIFT	(0x3)
#define PHY_CFG_TX_HS_XV_TUNE		(0x3 << 6)
#define PHY_CFG_TX_HS_XV_TUNE_SHIFT	(6)

#define USB_PHY_CFG_CTRL_9		(0x7c)
#define PHY_CFG_TX_PREEMP_TUNE		(0x7)
#define PHY_CFG_TX_PREEMP_TUNE_SHIFT	(0x0)
#define PHY_CFG_TX_RES_TUNE		(0x3 << 3)
#define PHY_CFG_TX_RES_TUNE_SHIFT	(0x3)
#define PHY_CFG_TX_RISE_TUNE		(0x3 << 5)
#define PHY_CFG_TX_RISE_TUNE_SHIFT	(0x5)
#define PHY_CFG_RCAL_BYPASS		BIT(7)
#define PHY_CFG_RCAL_BYPASS_SHIFT	(0x7)

#define USB_PHY_CFG_CTRL_10		(0x80)

#define USB_PHY_CFG0			(0x94)
#define DATAPATH_CTRL_OVERRIDE_EN	BIT(0)
#define CMN_CTRL_OVERRIDE_EN		BIT(1)

#define UTMI_PHY_CMN_CTRL0		(0x98)
#define TESTBURNIN			BIT(6)

#define USB_PHY_FSEL_SEL		(0xb8)
#define FSEL_SEL			BIT(0)

#define USB_PHY_APB_ACCESS_CMD		(0x130)
#define RW_ACCESS			BIT(0)
#define APB_START_CMD			BIT(1)
#define APB_LOGIC_RESET			BIT(2)

#define USB_PHY_APB_ACCESS_STATUS	(0x134)
#define ACCESS_DONE			BIT(0)
#define TIMED_OUT			BIT(1)
#define ACCESS_ERROR			BIT(2)
#define ACCESS_IN_PROGRESS		BIT(3)

#define USB_PHY_APB_ADDRESS		(0x138)
#define APB_REG_ADDR			(0xff)

#define USB_PHY_APB_WRDATA_LSB		(0x13c)
#define APB_REG_WRDATA_7_0		(0xf)

#define USB_PHY_APB_WRDATA_MSB		(0x140)
#define APB_REG_WRDATA_15_8		(0xf0)

#define USB_PHY_APB_RDDATA_LSB		(0x144)
#define APB_REG_RDDATA_7_0		(0xf)

#define USB_PHY_APB_RDDATA_MSB		(0x148)
#define APB_REG_RDDATA_15_8		(0xf0)

/* EUD CSR field */
#define EUD_EN2				BIT(0)

/* VIOCTL_EUD_DETECT register based EUD_DETECT field */
#define EUD_DETECT			BIT(0)

#define USB_HSPHY_1P2_VOL_MIN		1200000	/* uV */
#define USB_HSPHY_1P2_VOL_MAX		1200000	/* uV */
#define USB_HSPHY_1P2_HPM_LOAD		5905	/* uA */
#define USB_HSPHY_VDD_HPM_LOAD		7757	/* uA */

struct msm_eusb2_phy {
	struct usb_phy		phy;
	void __iomem		*base;

	/* EUD related parameters */
	void __iomem		*eud_enable_reg;
	void __iomem		*eud_detect_reg;

	struct clk		*ref_clk_src;
	struct clk		*ref_clk;
	struct reset_control	*phy_reset;

	struct regulator	*vdd;
	struct regulator	*vdda12;
	int			vdd_levels[3]; /* none, low, high */

	bool			clocks_enabled;
	bool			power_enabled;
	int			power_error;
	int			init_error;
	int			io_error;
	bool			suspended;
	bool			cable_connected;

	int			*param_override_seq;
	int			param_override_seq_cnt;

	struct usb_repeater	*ur;
	bool full_typec, generic_initialized;
	struct mutex generic_lock;
};

static inline bool is_eud_debug_mode_active(struct msm_eusb2_phy *phy)
{
	if (phy->eud_enable_reg &&
			(readl_relaxed(phy->eud_enable_reg) & EUD_EN2))
		return true;

	return false;
}

static int msm_eusb2_phy_clocks(struct msm_eusb2_phy *phy, bool on)
{
	int ret;

	if (phy->clocks_enabled == on)
		return 0;
	if (on) {
		ret = clk_prepare_enable(phy->ref_clk_src);
		if (ret)
			return ret;
		ret = clk_prepare_enable(phy->ref_clk);
		if (ret) {
			clk_disable_unprepare(phy->ref_clk_src);
			return ret;
		}
	} else {
		clk_disable_unprepare(phy->ref_clk);
		clk_disable_unprepare(phy->ref_clk_src);
	}
	phy->clocks_enabled = on;
	return 0;
}

static void msm_eusb2_phy_update_eud_detect(struct msm_eusb2_phy *phy, bool set)
{
	if (set)
		writel_relaxed(EUD_DETECT, phy->eud_detect_reg);
	else
		writel_relaxed(readl_relaxed(phy->eud_detect_reg) & ~EUD_DETECT,
					phy->eud_detect_reg);
}

static int msm_eusb2_phy_power_impl(struct msm_eusb2_phy *phy, bool on)
{
	int ret = 0;

	dev_dbg(phy->phy.dev, "turn %s regulators. power_enabled:%d\n",
			on ? "on" : "off", phy->power_enabled);

	if (phy->power_enabled == on)
		return 0;

	if (!on)
		goto clear_eud_det;

	ret = regulator_set_load(phy->vdd, USB_HSPHY_VDD_HPM_LOAD);
	if (ret < 0) {
		dev_err(phy->phy.dev, "Unable to set HPM of vdd:%d\n", ret);
		goto err_vdd;
	}

	ret = regulator_set_voltage(phy->vdd, phy->vdd_levels[1],
				    phy->vdd_levels[2]);
	if (ret) {
		dev_err(phy->phy.dev, "Unable to set voltage for hsusb vdd\n");
		goto put_vdd_lpm;
	}

	ret = regulator_enable(phy->vdd);
	if (ret) {
		dev_err(phy->phy.dev, "Unable to enable VDD\n");
		goto unconfig_vdd;
	}

	ret = regulator_set_load(phy->vdda12, USB_HSPHY_1P2_HPM_LOAD);
	if (ret < 0) {
		dev_err(phy->phy.dev, "Unable to set HPM of vdda12:%d\n", ret);
		goto disable_vdd;
	}

	ret = regulator_set_voltage(phy->vdda12, USB_HSPHY_1P2_VOL_MIN,
						USB_HSPHY_1P2_VOL_MAX);
	if (ret) {
		dev_err(phy->phy.dev,
				"Unable to set voltage for vdda12:%d\n", ret);
		goto put_vdda12_lpm;
	}

	ret = regulator_enable(phy->vdda12);
	if (ret) {
		dev_err(phy->phy.dev, "Unable to enable vdda12:%d\n", ret);
		goto unset_vdda12;
	}

	/* Make sure all the writes are processed before setting EUD_DETECT */
	mb();
	/* Set eud_detect_reg after powering on eUSB PHY rails to bring EUD out of reset */
	msm_eusb2_phy_update_eud_detect(phy, true);

	phy->power_enabled = true;
	pr_debug("eUSB2_PHY's regulators are turned ON.\n");
	return ret;

clear_eud_det:
	/* Clear eud_detect_reg to put EUD in reset */
	msm_eusb2_phy_update_eud_detect(phy, false);

	/* Make sure clearing EUD_DETECT is completed before turning off the regulators */
	mb();

	ret = regulator_disable(phy->vdda12);
	if (ret)
		return ret;

unset_vdda12:
	ret = regulator_set_voltage(phy->vdda12, 0, USB_HSPHY_1P2_VOL_MAX);
	if (ret < 0)
		return ret;

put_vdda12_lpm:
	ret = regulator_set_load(phy->vdda12, 0);
	if (ret < 0)
		return ret;

disable_vdd:
	ret = regulator_disable(phy->vdd);
	if (ret)
		return ret;

unconfig_vdd:
	ret = regulator_set_voltage(phy->vdd, phy->vdd_levels[0],
				    phy->vdd_levels[2]);
	if (ret < 0)
		return ret;

put_vdd_lpm:
	ret = regulator_set_load(phy->vdd, 0);
	if (ret < 0)
		return ret;

	/* case handling when regulator turning on failed */
	if (!phy->power_enabled)
		return -EINVAL;

err_vdd:
	phy->power_enabled = false;
	dev_dbg(phy->phy.dev, "eusb2_PHY's regulators are turned OFF.\n");
	return ret;
}

static int msm_eusb2_phy_power(struct msm_eusb2_phy *phy, bool on)
{
	int ret;

	if (phy->power_error)
		return phy->power_error;
	ret = msm_eusb2_phy_power_impl(phy, on);
	if (ret) {
		phy->power_error = ret;
		dev_err(phy->phy.dev,
			"power transaction failed: %d; further power changes blocked\n", ret);
	}
	return ret;
}

static void msm_eusb2_write_readback(struct msm_eusb2_phy *phy, u32 offset,
					const u32 mask, u32 val)
{
	u32 write_val, tmp;
	void __iomem *base = phy->base;

	if (phy->io_error)
		return;
	tmp = readl_relaxed(base + offset);

	tmp &= ~mask;
	write_val = tmp | val;

	writel_relaxed(write_val, base + offset);

	/* Read back to see if val was written */
	tmp = readl_relaxed(base + offset);
	tmp &= mask;

	if (tmp != val) {
		phy->io_error = -EIO;
		pr_err("write: %x to offset: %x FAILED\n", val, offset);
	}
}

static int msm_eusb2_phy_reset(struct msm_eusb2_phy *phy)
{
	int ret = reset_control_assert(phy->phy_reset);

	if (ret)
		return ret;
	usleep_range(100, 150);
	return reset_control_deassert(phy->phy_reset);
}

static void eusb2_phy_write_seq(struct msm_eusb2_phy *phy, u32 *seq, int cnt)
{
	int i;

	pr_debug("Seq count:%d\n", cnt);
	for (i = 0; i < cnt; i = i+2) {
		pr_debug("write 0x%02x to 0x%02x\n", seq[i], seq[i+1]);
		if (phy->io_error)
			return;
		writel_relaxed(seq[i], phy->base + seq[i+1]);
		if (readl_relaxed(phy->base + seq[i+1]) != seq[i])
			phy->io_error = -EIO;
	}
}

static void msm_eusb2_parameter_override(struct msm_eusb2_phy *phy)
{
	/* default parameters: tx pre-emphasis */
	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_9,
		PHY_CFG_TX_PREEMP_TUNE, (0 << PHY_CFG_TX_PREEMP_TUNE_SHIFT));

	/* tx rise/fall time */
	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_9,
		PHY_CFG_TX_RISE_TUNE, (0x2 << PHY_CFG_TX_RISE_TUNE_SHIFT));

	/* source impedance adjustment */
	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_9,
		PHY_CFG_TX_RES_TUNE, (0x1 << PHY_CFG_TX_RES_TUNE_SHIFT));

	/* dc voltage level adjustement */
	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_8,
		PHY_CFG_TX_HS_VREF_TUNE, (0x3 << PHY_CFG_TX_HS_VREF_TUNE_SHIFT));

	/* transmitter HS crossover adjustement */
	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_8,
		PHY_CFG_TX_HS_XV_TUNE, (0x0 << PHY_CFG_TX_HS_XV_TUNE_SHIFT));

	/* override init sequence using devicetree based values */
	eusb2_phy_write_seq(phy, phy->param_override_seq,
		phy->param_override_seq_cnt);


}

static void msm_eusb2_ref_clk_init(struct usb_phy *uphy)
{
	unsigned long ref_clk_freq;
	struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);

	ref_clk_freq = clk_get_rate(phy->ref_clk_src);
	switch (ref_clk_freq) {
	case 19200000:
		msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL_COMMON0,
			FSEL, FSEL_19_2_MHZ_VAL);

		msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_2,
			PHY_CFG_PLL_FB_DIV_7_0, DIV_7_0_19_2_MHZ_VAL);

		msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_3,
			PHY_CFG_PLL_FB_DIV_11_8, DIV_11_8_19_2_MHZ_VAL);
		break;
	case 38400000:
		msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL_COMMON0,
			FSEL, FSEL_38_4_MHZ_VAL);

		msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_2,
			PHY_CFG_PLL_FB_DIV_7_0, DIV_7_0_38_4_MHZ_VAL);

		msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_3,
			PHY_CFG_PLL_FB_DIV_11_8, DIV_11_8_38_4_MHZ_VAL);
		break;
	default:
		dev_err(uphy->dev, "unsupported ref_clk_freq:%lu\n",
						ref_clk_freq);
	}

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_3,
			PHY_CFG_PLL_REF_DIV, PLL_REF_DIV_VAL);
}

static int msm_eusb2_repeater_reset_and_init(struct msm_eusb2_phy *phy)
{
	int ret;

	phy->ur->flags = phy->phy.flags;
	ret = usb_repeater_powerup(phy->ur);
	if (ret)
		return ret;
	ret = usb_repeater_reset(phy->ur, true);
	if (!ret)
		ret = usb_repeater_init(phy->ur);
	if (ret) {
		usb_repeater_reset(phy->ur, false);
		usb_repeater_powerdown(phy->ur);
	}
	return ret;
}

static unsigned int diag_init;
module_param_named(diag_init, diag_init, uint, 0444);

static int msm_eusb2_phy_init_impl(struct usb_phy *uphy);
static int msm_eusb2_phy_init(struct usb_phy *uphy)
{
	int ret;

	WRITE_ONCE(diag_init, 10000 + EINPROGRESS);
	ret = msm_eusb2_phy_init_impl(uphy);
	container_of(uphy, struct msm_eusb2_phy, phy)->init_error = ret;
	if (ret) {
		struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);

		if (!is_eud_debug_mode_active(phy)) {
			msm_eusb2_phy_clocks(phy, false);
			if (!msm_eusb2_phy_power(phy, false)) {
				usb_repeater_reset(phy->ur, false);
				usb_repeater_powerdown(phy->ur);
			}
		}
	}
	WRITE_ONCE(diag_init, (READ_ONCE(diag_init) / 10000) * 10000 - ret);
	return ret;
}

static int msm_eusb2_phy_init_impl(struct usb_phy *uphy)
{
	struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);
	int ret;

	dev_info(uphy->dev, "phy_flags:%x\n", phy->phy.flags);
	if ((phy->phy.flags & PHY_HOST_MODE) && !phy->full_typec)
		return -EOPNOTSUPP;
	if (is_eud_debug_mode_active(phy)) {
		ret = msm_eusb2_phy_power(phy, true);
		if (ret)
			return ret;
		ret = msm_eusb2_phy_clocks(phy, true);
		if (ret)
			return ret;
		return msm_eusb2_repeater_reset_and_init(phy);
	}

	WRITE_ONCE(diag_init, 2 * 10000 + EINPROGRESS);
	ret = msm_eusb2_phy_power(phy, true);
	if (ret)
		return ret;

	/* Bring eUSB2 repeater out of reset and initialized before eUSB2 PHY */
	WRITE_ONCE(diag_init, 3 * 10000 + EINPROGRESS);
	ret = msm_eusb2_repeater_reset_and_init(phy);
	if (ret)
		return ret;

	WRITE_ONCE(diag_init, 4 * 10000 + EINPROGRESS);
	ret = msm_eusb2_phy_clocks(phy, true);
	if (ret)
		return ret;

	WRITE_ONCE(diag_init, 5 * 10000 + EINPROGRESS);
	ret = msm_eusb2_phy_reset(phy);
	if (ret)
		return ret;

	msm_eusb2_write_readback(phy, USB_PHY_CFG0,
			CMN_CTRL_OVERRIDE_EN, CMN_CTRL_OVERRIDE_EN);

	msm_eusb2_write_readback(phy, USB_PHY_UTMI_CTRL5, POR, POR);

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL_COMMON0,
			PHY_ENABLE | RETENABLEN, PHY_ENABLE | RETENABLEN);

	msm_eusb2_write_readback(phy, USB_PHY_APB_ACCESS_CMD,
			APB_LOGIC_RESET, APB_LOGIC_RESET);

	msm_eusb2_write_readback(phy, UTMI_PHY_CMN_CTRL0, TESTBURNIN, 0);

	msm_eusb2_write_readback(phy, USB_PHY_FSEL_SEL,
			FSEL_SEL, FSEL_SEL);

	/* update ref_clk related registers */
	WRITE_ONCE(diag_init, 6 * 10000 + EINPROGRESS);
	msm_eusb2_ref_clk_init(uphy);

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_1,
			PHY_CFG_PLL_CPBIAS_CNTRL,
			(0x1 << PHY_CFG_PLL_CPBIAS_CNTRL_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_4,
			PHY_CFG_PLL_INT_CNTRL,
			(0x8 << PHY_CFG_PLL_INT_CNTRL_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_4,
			PHY_CFG_PLL_GMP_CNTRL,
			(0x1 << PHY_CFG_PLL_GMP_CNTRL_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_5,
			PHY_CFG_PLL_PROP_CNTRL,
			(0x10 << PHY_CFG_PLL_PROP_CNTRL_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_6,
			PHY_CFG_PLL_VCO_CNTRL,
			(0x0 << PHY_CFG_PLL_VCO_CNTRL_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_CFG_CTRL_5,
			PHY_CFG_PLL_VREF_TUNE,
			(0x1 << PHY_CFG_PLL_VREF_TUNE_SHIFT));

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL2,
			VBUS_DET_EXT_SEL, VBUS_DET_EXT_SEL);

	/* set parameter override if needed */
	WRITE_ONCE(diag_init, 7 * 10000 + EINPROGRESS);
	msm_eusb2_parameter_override(phy);

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL2,
			USB2_SUSPEND_N_SEL | USB2_SUSPEND_N,
			USB2_SUSPEND_N_SEL | USB2_SUSPEND_N);

	msm_eusb2_write_readback(phy, USB_PHY_UTMI_CTRL0, SLEEPM, SLEEPM);

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL_COMMON0,
			SIDDQ_SEL, SIDDQ_SEL);

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL_COMMON0,
			SIDDQ, 0);

	msm_eusb2_write_readback(phy, USB_PHY_UTMI_CTRL5, POR, 0);

	msm_eusb2_write_readback(phy, USB_PHY_HS_PHY_CTRL2,
			USB2_SUSPEND_N_SEL, 0);

	msm_eusb2_write_readback(phy, USB_PHY_CFG0,
			CMN_CTRL_OVERRIDE_EN, 0x00);

	WRITE_ONCE(diag_init, 8 * 10000 + EINPROGRESS);
	return phy->io_error;
}

static int msm_eusb2_phy_set_suspend(struct usb_phy *uphy, int suspend)
{
	struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);

	int ret;

	if (!suspend && phy->init_error)
		return phy->init_error;

	if (phy->suspended && suspend) {
		dev_dbg(uphy->dev, "USB PHY is already suspended\n");
		return 0;
	}

	dev_dbg(uphy->dev, "phy->flags:0x%x\n", phy->phy.flags);
	if (suspend) {
		/* Bus suspend handling */
		if (phy->cable_connected ||
			(phy->phy.flags & PHY_HOST_MODE)) {
			msm_eusb2_phy_clocks(phy, false);
			goto suspend_exit;
		}

		/* With EUD spoof disconnect, keep clk and ldos on */
		if ((phy->phy.flags & EUD_SPOOF_DISCONNECT) || is_eud_debug_mode_active(phy))
			goto suspend_exit;

		msm_eusb2_phy_clocks(phy, false);
		ret = msm_eusb2_phy_power(phy, false);
		if (ret)
			return ret;

		/* Hold repeater into reset after powering down PHY */
		ret = usb_repeater_reset(phy->ur, false);
		if (ret)
			return ret;
		ret = usb_repeater_powerdown(phy->ur);
		if (ret)
			return ret;
	} else {
		/* Bus resume and cable connect handling */
		ret = msm_eusb2_phy_power(phy, true);
		if (ret)
			return ret;
		ret = msm_eusb2_phy_clocks(phy, true);
		if (ret)
			return ret;
	}

suspend_exit:
	phy->suspended = !!suspend;
	return 0;
}

static int msm_eusb2_phy_notify_connect(struct usb_phy *uphy,
				       enum usb_device_speed speed)
{
	struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);

	if (speed > USB_SPEED_HIGH)
		return -EOPNOTSUPP;
	phy->cable_connected = true;
	return 0;
}

static int msm_eusb2_phy_notify_disconnect(struct usb_phy *uphy,
				       enum usb_device_speed speed)
{
	struct msm_eusb2_phy *phy = container_of(uphy, struct msm_eusb2_phy, phy);

	if (is_eud_debug_mode_active(phy) && !(phy->phy.flags & EUD_SPOOF_DISCONNECT)) {
		msm_eusb2_phy_update_eud_detect(phy, false);
		/* Ensure that EUD disable occurs before re-enabling */
		mb();
		msm_eusb2_phy_update_eud_detect(phy, true);
	}

	phy->cable_connected = false;
	return 0;
}

/* The full profile exposes one generic PHY owner, retaining exact OEM power,
 * clocks, reset and repeater tuning. The rescue profile keeps its legacy API.
 */
static int uke_eusb2_generic_init(struct phy *generic)
{
	struct msm_eusb2_phy *phy = phy_get_drvdata(generic);
	int ret;
	mutex_lock(&phy->generic_lock);
	ret = msm_eusb2_phy_init(&phy->phy);
	phy->generic_initialized = !ret;
	phy->suspended = false;
	mutex_unlock(&phy->generic_lock);
	return ret;
}

static int uke_eusb2_generic_exit(struct phy *generic)
{
	struct msm_eusb2_phy *phy = phy_get_drvdata(generic);
	int ret;
	mutex_lock(&phy->generic_lock);
	msm_eusb2_phy_clocks(phy, false);
	ret = msm_eusb2_phy_power(phy, false);
	if (!ret) ret = usb_repeater_reset(phy->ur, false);
	if (!ret) ret = usb_repeater_powerdown(phy->ur);
	phy->generic_initialized = false;
	phy->init_error = ret;
	mutex_unlock(&phy->generic_lock);
	return ret;
}

static int uke_eusb2_generic_power_on(struct phy *generic)
{
	struct msm_eusb2_phy *phy = phy_get_drvdata(generic);
	int ret;
	mutex_lock(&phy->generic_lock);
	ret = phy->init_error;
	if (!ret)
		ret = phy->generic_initialized ? msm_eusb2_phy_clocks(phy, true) : -EHOSTDOWN;
	if (!ret) phy->suspended = false;
	mutex_unlock(&phy->generic_lock);
	return ret;
}

static int uke_eusb2_generic_power_off(struct phy *generic)
{
	struct msm_eusb2_phy *phy = phy_get_drvdata(generic);
	/* Connected-bus retention matches OEM suspend. exit() releases the rails. */
	mutex_lock(&phy->generic_lock);
	msm_eusb2_phy_clocks(phy, false);
	phy->suspended = true;
	mutex_unlock(&phy->generic_lock);
	return 0;
}

static int uke_eusb2_generic_mode(struct phy *generic, enum phy_mode mode, int submode)
{
	struct msm_eusb2_phy *phy = phy_get_drvdata(generic);
	unsigned int flags, previous;
	int ret = 0;

	if (mode != PHY_MODE_USB_HOST && mode != PHY_MODE_USB_DEVICE)
		return -EOPNOTSUPP;

	mutex_lock(&phy->generic_lock);
	flags = phy->phy.flags & ~PHY_HOST_MODE;
	if (mode == PHY_MODE_USB_HOST)
		flags |= PHY_HOST_MODE;

	/* A failed full init or power-down must be reconciled by init(). */
	if (!phy->generic_initialized && phy->init_error) {
		ret = phy->init_error;
		goto out;
	}

	/* A failed partial update invalidates even the previous role. */
	if (flags == phy->phy.flags && !phy->init_error)
		goto out;

	previous = phy->ur->flags;
	phy->ur->flags = flags;
	if (phy->generic_initialized) {
		ret = usb_repeater_init(phy->ur);
		phy->init_error = ret;
		if (ret) {
			phy->ur->flags = previous;
			goto out;
		}
	}
	phy->phy.flags = flags;
out:
	mutex_unlock(&phy->generic_lock);
	return ret;
}

static const struct phy_ops uke_eusb2_generic_ops = {
	.init = uke_eusb2_generic_init, .exit = uke_eusb2_generic_exit,
	.power_on = uke_eusb2_generic_power_on, .power_off = uke_eusb2_generic_power_off,
	.set_mode = uke_eusb2_generic_mode, .owner = THIS_MODULE,
};

static unsigned int diag_probe;
module_param_named(diag_probe, diag_probe, uint, 0444);

static int msm_eusb2_phy_probe_impl(struct platform_device *pdev);
static int msm_eusb2_phy_probe(struct platform_device *pdev)
{
	int ret;

	WRITE_ONCE(diag_probe, 10000 + EINPROGRESS);
	ret = msm_eusb2_phy_probe_impl(pdev);
	WRITE_ONCE(diag_probe, (READ_ONCE(diag_probe) / 10000) * 10000 - ret);
	return ret;
}

static int msm_eusb2_phy_probe_impl(struct platform_device *pdev)
{
	struct msm_eusb2_phy *phy;
	struct device *dev = &pdev->dev;
	struct resource *res;
	int ret = 0;
	struct usb_repeater *ur = NULL;

	phy = devm_kzalloc(dev, sizeof(*phy), GFP_KERNEL);
	if (!phy) {
		ret = -ENOMEM;
		goto err_ret;
	}
	WRITE_ONCE(diag_probe, 2 * 10000 + EINPROGRESS);
	ur = devm_usb_get_repeater_by_phandle(dev, "usb-repeater", 0);
	if (IS_ERR(ur)) {
		ret = PTR_ERR(ur);
		goto err_ret;
	}

	WRITE_ONCE(diag_probe, 3 * 10000 + EINPROGRESS);
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM,
						"eusb2_phy_base");
	if (!res) {
		dev_err(dev, "missing eusb2phy memory resource\n");
		ret = -ENODEV;
		goto err_ret;
	}

	phy->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(phy->base)) {
		dev_err(dev, "ioremap failed\n");
		ret = -ENODEV;
		goto err_ret;
	}

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "eud_enable_reg");
	if (res) {
		phy->eud_enable_reg = devm_ioremap_resource(dev, res);
		if (IS_ERR(phy->eud_enable_reg)) {
			ret = PTR_ERR(phy->eud_enable_reg);
			dev_err(dev, "eud_enable_reg ioremap err:%d\n", ret);
			goto err_ret;
		}
	}

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "eud_detect_reg");
	if (!res) {
		dev_err(dev, "missing eud_detect register address\n");
		ret = -ENODEV;
		goto err_ret;
	}

	phy->eud_detect_reg = devm_ioremap_resource(dev, res);
	if (IS_ERR(phy->eud_detect_reg)) {
		ret = PTR_ERR(phy->eud_detect_reg);
		dev_err(dev, "eud_detect_reg ioremap err:%d\n", ret);
		goto err_ret;
	}

	WRITE_ONCE(diag_probe, 4 * 10000 + EINPROGRESS);
	phy->ref_clk_src = devm_clk_get(dev, "ref_clk_src");
	if (IS_ERR(phy->ref_clk_src)) {
		dev_err(dev, "clk get failed for ref_clk_src\n");
		ret = PTR_ERR(phy->ref_clk_src);
		goto err_ret;
	}

	phy->ref_clk = devm_clk_get(dev, "ref_clk");
	if (IS_ERR(phy->ref_clk)) {
		dev_err(dev, "clk get failed for ref_clk\n");
		ret = PTR_ERR(phy->ref_clk);
		goto err_ret;
	}

	if (clk_get_rate(phy->ref_clk_src) != 19200000 &&
	    clk_get_rate(phy->ref_clk_src) != 38400000)
		return -EINVAL;

	WRITE_ONCE(diag_probe, 5 * 10000 + EINPROGRESS);
	phy->phy_reset = devm_reset_control_get(dev, "phy_reset");
	if (IS_ERR(phy->phy_reset)) {
		ret = PTR_ERR(phy->phy_reset);
		goto err_ret;
	}

	ret = of_property_read_u32_array(dev->of_node, "qcom,vdd-voltage-level",
					 (u32 *) phy->vdd_levels,
					 ARRAY_SIZE(phy->vdd_levels));
	if (ret) {
		dev_err(dev, "error reading qcom,vdd-voltage-level property\n");
		goto err_ret;
	}

	WRITE_ONCE(diag_probe, 6 * 10000 + EINPROGRESS);
	phy->vdd = devm_regulator_get(dev, "vdd");
	if (IS_ERR(phy->vdd)) {
		dev_err(dev, "unable to get vdd supply\n");
		ret = PTR_ERR(phy->vdd);
		goto err_ret;
	}

	phy->vdda12 = devm_regulator_get(dev, "vdda12");
	if (IS_ERR(phy->vdda12)) {
		dev_err(dev, "unable to get vdda12 supply\n");
		ret = PTR_ERR(phy->vdda12);
		goto err_ret;
	}

	WRITE_ONCE(diag_probe, 7 * 10000 + EINPROGRESS);
	phy->param_override_seq_cnt = of_property_count_elems_of_size(
					dev->of_node, "qcom,param-override-seq",
					sizeof(*phy->param_override_seq));
	if (phy->param_override_seq_cnt % 2) {
		dev_err(dev, "invalid param_override_seq_len\n");
		ret = -EINVAL;
		goto err_ret;
	}

	if (phy->param_override_seq_cnt > 0) {
		phy->param_override_seq = devm_kcalloc(dev,
				phy->param_override_seq_cnt,
				sizeof(*phy->param_override_seq),
				GFP_KERNEL);
		if (!phy->param_override_seq) {
			ret = -ENOMEM;
			goto err_ret;
		}

		ret = of_property_read_u32_array(dev->of_node,
				"qcom,param-override-seq",
				phy->param_override_seq,
				phy->param_override_seq_cnt);
		if (ret) {
			dev_err(dev, "qcom,param-override-seq read failed %d\n",
				ret);
			goto err_ret;
		}
	}

	if (phy->param_override_seq_cnt != 2 ||
	    phy->param_override_seq[0] != 0 || phy->param_override_seq[1] != 0x58)
		return dev_err_probe(dev, -EINVAL, "unexpected Uke PHY tuning sequence\n");

	phy->ur = ur;
	phy->phy.dev = dev;
	platform_set_drvdata(pdev, phy);
	phy->full_typec = of_device_is_compatible(dev->of_node, "qcom,sm7675-eusb2-typec");
	if (phy->full_typec) {
		struct phy_provider *provider;
		struct phy *generic;
		if (is_eud_debug_mode_active(phy))
			return dev_err_probe(dev, -EBUSY, "EUD owns the eUSB2 PHY\n");
		if (!device_link_add(dev, ur->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
			return -ENOMEM;
		mutex_init(&phy->generic_lock);
		generic = devm_phy_create(dev, NULL, &uke_eusb2_generic_ops);
		if (IS_ERR(generic)) return PTR_ERR(generic);
		phy_set_drvdata(generic, phy);
		provider = devm_of_phy_provider_register(dev, of_phy_simple_xlate);
		return PTR_ERR_OR_ZERO(provider);
	}

	phy->phy.init			= msm_eusb2_phy_init;
	phy->phy.set_suspend		= msm_eusb2_phy_set_suspend;
	phy->phy.notify_connect		= msm_eusb2_phy_notify_connect;
	phy->phy.notify_disconnect	= msm_eusb2_phy_notify_disconnect;
	phy->phy.type			= USB_PHY_TYPE_USB2;

	WRITE_ONCE(diag_probe, 8 * 10000 + EINPROGRESS);
	ret = usb_add_phy_dev(&phy->phy);
	if (ret)
		goto err_ret;


	/*
	 * EUD may be enable in boot loader and to keep EUD session alive across
	 * kernel boot till USB phy driver is initialized based on cable status,
	 * keep LDOs, clocks and repeater on here.
	 */
	if (is_eud_debug_mode_active(phy)) {
		ret = msm_eusb2_phy_init(&phy->phy);
		if (ret) {
			usb_remove_phy(&phy->phy);
			return ret;
		}
	}

	return 0;

err_ret:
	return ret;
}

static void msm_eusb2_phy_remove(struct platform_device *pdev)
{
	struct msm_eusb2_phy *phy = platform_get_drvdata(pdev);

	if (!phy->full_typec)
		usb_remove_phy(&phy->phy);
	msm_eusb2_phy_clocks(phy, false);
	if (msm_eusb2_phy_power(phy, false))
		return;
	usb_repeater_reset(phy->ur, false);
	usb_repeater_powerdown(phy->ur);
}

static const struct of_device_id msm_usb_id_table[] = {
	{ .compatible = "qcom,sm7675-eusb2-typec" },
	{
		.compatible = "qcom,usb-snps-eusb2-phy",
	},
	{ },
};
MODULE_DEVICE_TABLE(of, msm_usb_id_table);

static struct platform_driver msm_eusb2_phy_driver = {
	.probe		= msm_eusb2_phy_probe,
	.remove		= msm_eusb2_phy_remove,
	.driver = {
		.name	= "msm-eusb2-phy-uke",
		.suppress_bind_attrs = true,
		.of_match_table = of_match_ptr(msm_usb_id_table),
	},
};

module_platform_driver(msm_eusb2_phy_driver);
MODULE_DESCRIPTION("MSM USB eUSB2 PHY driver");
MODULE_LICENSE("GPL v2");
