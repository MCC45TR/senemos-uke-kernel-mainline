// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
 * Copyright (c) 2020-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022-2023 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/mailbox_controller.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#define APSS_CPUCP_MBOX_CMD_OFF			0x4

/* Tx Registers */
#define APSS_CPUCP_TX_MBOX_CMD(i)		(0x100 + ((i) * 8))

/* Rx Registers */
#define APSS_CPUCP_RX_MBOX_CMD(i)		(0x100 + ((i) * 8))
#define APSS_CPUCP_RX_MBOX_MAP			0x4000
#define APSS_CPUCP_RX_MBOX_STAT			0x4400
#define APSS_CPUCP_RX_MBOX_CLEAR		0x4800
#define APSS_CPUCP_RX_MBOX_EN			0x4c00
#define APSS_CPUCP_RX_MBOX_CMD_MASK		GENMASK_ULL(63, 0)

#define UKE_CPUCP_CHANNELS			2
#define UKE_CPUCP_SEND_IRQ			0xc
#define UKE_CPUCP_SEND_BIT			BIT(28)
#define UKE_CPUCP_CLEAR_IRQ			0x308
#define UKE_CPUCP_STATUS_IRQ			0x30c
#define UKE_CPUCP_RX_BIT				BIT(3)
#define UKE_CPUCP_DOMAIN_STRIDE			0x1000

/**
 * struct qcom_cpucp_mbox_data - Per-hardware mailbox configuration data
 * @num_chans:			Number of IPC channels supported by this hardware
 * @uke_legacy:			Use the exact Uke OEM two-channel doorbell layout
 */
struct qcom_cpucp_mbox_data {
	int num_chans;
	bool uke_legacy;
};

/**
 * struct qcom_cpucp_mbox - Holder for the mailbox driver
 * @chans:			The mailbox channel
 * @mbox:			The mailbox controller
 * @tx_base:			Base address of the CPUCP tx registers
 * @rx_base:			Base address of the CPUCP rx registers
 */
struct qcom_cpucp_mbox {
	struct mbox_chan *chans;
	struct mbox_controller mbox;
	void __iomem *tx_base;
	void __iomem *rx_base;
	int irq;
};

static bool qcom_cpucp_uke_resources(struct platform_device *pdev)
{
	struct resource *tx = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	struct resource *rx = platform_get_resource(pdev, IORESOURCE_MEM, 1);

	return of_machine_is_compatible("xiaomi,uke") && tx && rx &&
		tx->start == 0x17400000 && resource_size(tx) == 0x10 &&
		rx->start == 0x17d90000 && resource_size(rx) == 0x2000;
}

static void __iomem *qcom_cpucp_map_rx(struct platform_device *pdev, bool uke_legacy)
{
	struct resource *res;
	void __iomem *base;

	if (!uke_legacy)
		return devm_of_iomap(&pdev->dev, pdev->dev.of_node, 0, NULL);
	if (!qcom_cpucp_uke_resources(pdev))
		return ERR_PTR(-EINVAL);

	/* The OEM RX domains share a page with qcom-cpufreq-hw. */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	base = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	return base ? base : ERR_PTR(-ENOMEM);
}

static irqreturn_t qcom_cpucp_uke_irq_fn(int irq, void *data)
{
	struct qcom_cpucp_mbox *cpucp = data;
	unsigned long flags;
	int i;

	for (i = 0; i < UKE_CPUCP_CHANNELS; i++) {
		struct mbox_chan *chan = &cpucp->chans[i];
		void __iomem *domain = cpucp->rx_base + i * UKE_CPUCP_DOMAIN_STRIDE;
		bool claimed;

		if (!(readl(domain + UKE_CPUCP_STATUS_IRQ) & UKE_CPUCP_RX_BIT))
			continue;
		spin_lock_irqsave(&chan->lock, flags);
		claimed = chan->con_priv;
		writel(UKE_CPUCP_RX_BIT, domain + UKE_CPUCP_CLEAR_IRQ);
		mb();
		spin_unlock_irqrestore(&chan->lock, flags);
		/* SCMI notification handling can re-enter the mailbox TX path. */
		if (claimed)
			mbox_chan_received_data(chan, NULL);
	}

	return IRQ_HANDLED;
}

static int qcom_cpucp_uke_startup(struct mbox_chan *chan)
{
	unsigned long flags;

	spin_lock_irqsave(&chan->lock, flags);
	chan->con_priv = chan->mbox;
	spin_unlock_irqrestore(&chan->lock, flags);
	return 0;
}

static void qcom_cpucp_uke_shutdown(struct mbox_chan *chan)
{
	struct qcom_cpucp_mbox *cpucp =
		container_of(chan->mbox, struct qcom_cpucp_mbox, mbox);
	unsigned long flags;

	spin_lock_irqsave(&chan->lock, flags);
	chan->con_priv = NULL;
	spin_unlock_irqrestore(&chan->lock, flags);
	synchronize_irq(cpucp->irq);
}

static int qcom_cpucp_uke_send_data(struct mbox_chan *chan, void *data)
{
	struct qcom_cpucp_mbox *cpucp =
		container_of(chan->mbox, struct qcom_cpucp_mbox, mbox);

	writel(UKE_CPUCP_SEND_BIT, cpucp->tx_base + UKE_CPUCP_SEND_IRQ);
	return 0;
}

static const struct mbox_chan_ops qcom_cpucp_uke_ops = {
	.startup = qcom_cpucp_uke_startup,
	.shutdown = qcom_cpucp_uke_shutdown,
	.send_data = qcom_cpucp_uke_send_data,
};

static inline int channel_number(struct mbox_chan *chan)
{
	return chan - chan->mbox->chans;
}

static irqreturn_t qcom_cpucp_mbox_irq_fn(int irq, void *data)
{
	struct qcom_cpucp_mbox *cpucp = data;
	u64 status;
	int i;

	status = readq(cpucp->rx_base + APSS_CPUCP_RX_MBOX_STAT);

	for_each_set_bit(i, (unsigned long *)&status, cpucp->mbox.num_chans) {
		u64 val = readq(cpucp->rx_base + APSS_CPUCP_RX_MBOX_CMD(i));
		struct mbox_chan *chan = &cpucp->chans[i];
		struct mbox_client *cl;
		unsigned long flags;

		/*
		 * Provide mutual exclusion with changes to chan->cl.
		 * Save cl locally and clear the HW interrupt inside the lock,
		 * then invoke mbox_chan_received_data() outside the lock to
		 * avoid a PREEMPT_RT self-deadlock: mbox_chan_received_data()
		 * can call back into mbox_send_message() via scmi_rx_callback()
		 * -> mailbox_clear_channel(), which re-acquires chan->lock
		 * (converted to an rt_spinlock under PREEMPT_RT).
		 */
		spin_lock_irqsave(&chan->lock, flags);
		cl = chan->cl;
		writeq(BIT(i), cpucp->rx_base + APSS_CPUCP_RX_MBOX_CLEAR);
		spin_unlock_irqrestore(&chan->lock, flags);

		if (cl)
			mbox_chan_received_data(chan, &val);
	}

	return IRQ_HANDLED;
}

static int qcom_cpucp_mbox_startup(struct mbox_chan *chan)
{
	struct qcom_cpucp_mbox *cpucp = container_of(chan->mbox, struct qcom_cpucp_mbox, mbox);
	unsigned long chan_id = channel_number(chan);
	u64 val;

	val = readq(cpucp->rx_base + APSS_CPUCP_RX_MBOX_EN);
	val |= BIT(chan_id);
	writeq(val, cpucp->rx_base + APSS_CPUCP_RX_MBOX_EN);

	return 0;
}

static void qcom_cpucp_mbox_shutdown(struct mbox_chan *chan)
{
	struct qcom_cpucp_mbox *cpucp = container_of(chan->mbox, struct qcom_cpucp_mbox, mbox);
	unsigned long chan_id = channel_number(chan);
	u64 val;

	val = readq(cpucp->rx_base + APSS_CPUCP_RX_MBOX_EN);
	val &= ~BIT(chan_id);
	writeq(val, cpucp->rx_base + APSS_CPUCP_RX_MBOX_EN);
}

static int qcom_cpucp_mbox_send_data(struct mbox_chan *chan, void *data)
{
	struct qcom_cpucp_mbox *cpucp = container_of(chan->mbox, struct qcom_cpucp_mbox, mbox);
	unsigned long chan_id = channel_number(chan);
	u32 *val = data;

	/*
	 * mailbox_clear_channel() calls mbox_send_message() with NULL data to
	 * signal the remote side that the channel has been cleared.  Nothing
	 * needs to be written to the TX register in that case, so just return.
	 */
	if (!val)
		return 0;

	writel(*val, cpucp->tx_base + APSS_CPUCP_TX_MBOX_CMD(chan_id) + APSS_CPUCP_MBOX_CMD_OFF);

	return 0;
}

static const struct mbox_chan_ops qcom_cpucp_mbox_chan_ops = {
	.startup = qcom_cpucp_mbox_startup,
	.send_data = qcom_cpucp_mbox_send_data,
	.shutdown = qcom_cpucp_mbox_shutdown
};

static int qcom_cpucp_mbox_probe(struct platform_device *pdev)
{
	const struct qcom_cpucp_mbox_data *data;
	struct device *dev = &pdev->dev;
	struct qcom_cpucp_mbox *cpucp;
	struct mbox_controller *mbox;
	int irq, ret;

	data = of_device_get_match_data(dev);
	if (!data)
		return dev_err_probe(dev, -EINVAL, "No match data found\n");
	if (data->uke_legacy && !qcom_cpucp_uke_resources(pdev))
		return dev_err_probe(dev, -EINVAL, "Uke CPUCP resource contract differs\n");

	cpucp = devm_kzalloc_obj(dev, *cpucp);
	if (!cpucp)
		return -ENOMEM;

	cpucp->chans = devm_kzalloc_objs(dev, *cpucp->chans, data->num_chans);
	if (!cpucp->chans)
		return -ENOMEM;

	cpucp->rx_base = qcom_cpucp_map_rx(pdev, data->uke_legacy);
	if (IS_ERR(cpucp->rx_base))
		return PTR_ERR(cpucp->rx_base);

	cpucp->tx_base = devm_of_iomap(dev, dev->of_node, data->uke_legacy ? 0 : 1, NULL);
	if (IS_ERR(cpucp->tx_base))
		return PTR_ERR(cpucp->tx_base);

	if (!data->uke_legacy) {
		writeq(0, cpucp->rx_base + APSS_CPUCP_RX_MBOX_EN);
		writeq(0, cpucp->rx_base + APSS_CPUCP_RX_MBOX_CLEAR);
		writeq(0, cpucp->rx_base + APSS_CPUCP_RX_MBOX_MAP);
	}

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;
	cpucp->irq = irq;

	ret = devm_request_irq(dev, irq,
			       data->uke_legacy ? qcom_cpucp_uke_irq_fn : qcom_cpucp_mbox_irq_fn,
			       IRQF_TRIGGER_HIGH | IRQF_NO_SUSPEND |
			       (data->uke_legacy ? IRQF_NO_AUTOEN : 0), "apss_cpucp_mbox", cpucp);
	if (ret < 0)
		return ret;

	if (!data->uke_legacy)
		writeq(APSS_CPUCP_RX_MBOX_CMD_MASK, cpucp->rx_base + APSS_CPUCP_RX_MBOX_MAP);

	mbox = &cpucp->mbox;
	mbox->dev = dev;
	mbox->num_chans = data->num_chans;
	mbox->chans = cpucp->chans;
	mbox->ops = data->uke_legacy ? &qcom_cpucp_uke_ops : &qcom_cpucp_mbox_chan_ops;

	ret = devm_mbox_controller_register(dev, mbox);
	if (ret)
		return dev_err_probe(dev, ret, "Failed to create mailbox\n");
	/* Legacy RX must not run before mailbox channel locks are initialized. */
	if (data->uke_legacy)
		enable_irq(irq);

	return 0;
}

static const struct qcom_cpucp_mbox_data qcom_x1e80100_mbox_data = {
	.num_chans = 3,
};

static const struct qcom_cpucp_mbox_data qcom_nord_mbox_data = {
	.num_chans = 16,
};

static const struct qcom_cpucp_mbox_data qcom_uke_mbox_data = {
	.num_chans = UKE_CPUCP_CHANNELS,
	.uke_legacy = true,
};

static const struct of_device_id qcom_cpucp_mbox_of_match[] = {
	{ .compatible = "qcom,cpucp", .data = &qcom_uke_mbox_data },
	{ .compatible = "qcom,nord-cpucp-mbox", .data = &qcom_nord_mbox_data },
	{ .compatible = "qcom,x1e80100-cpucp-mbox", .data = &qcom_x1e80100_mbox_data },
	{}
};
MODULE_DEVICE_TABLE(of, qcom_cpucp_mbox_of_match);

static struct platform_driver qcom_cpucp_mbox_driver = {
	.probe = qcom_cpucp_mbox_probe,
	.driver = {
		.name = "qcom_cpucp_mbox",
		.of_match_table = qcom_cpucp_mbox_of_match,
	},
};

static int __init qcom_cpucp_mbox_init(void)
{
	return platform_driver_register(&qcom_cpucp_mbox_driver);
}
core_initcall(qcom_cpucp_mbox_init);

static void __exit qcom_cpucp_mbox_exit(void)
{
	platform_driver_unregister(&qcom_cpucp_mbox_driver);
}
module_exit(qcom_cpucp_mbox_exit);

MODULE_DESCRIPTION("QTI CPUCP MBOX Driver");
MODULE_LICENSE("GPL");
