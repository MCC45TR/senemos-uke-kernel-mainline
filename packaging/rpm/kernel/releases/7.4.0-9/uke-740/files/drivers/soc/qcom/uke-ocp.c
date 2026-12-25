// SPDX-License-Identifier: GPL-2.0-only
/*
 * Uke PMK8550 power fault history. Record format from Qualcomm's GPL
 * qti-ocp-notifier.c, MiCode uke-v-oss 5712080a. Uke routes are from
 * cliffs-mtp.dtsi and cliffs-pmic-overlay.dtsi at 94c84aeb.
 * A DT target alone cannot attribute an event to a physical regulator.
 */
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#define UKE_OCP_BYTES 6
#define UKE_OCP_BUS "/soc/qcom,spmi@c42d000"
#define UKE_OCP_BANK UKE_OCP_BUS "/qcom,pmk8550@0/sdam@7000"
#define UKE_OCP_CELL UKE_OCP_BANK "/ocp-log@76"

static bool monitor;
module_param(monitor, bool, 0400);
MODULE_PARM_DESC(monitor, "Listen for PMK8550 regulator history changes on Uke");

struct uke_ocp {
	struct nvmem_cell *cell;
	struct device *dev;
	atomic64_t events;
	bool listening;
};

static bool uke_ocp_at(struct device_node *node, const char *path)
{
	struct device_node *expected = of_find_node_by_path(path);
	bool match = expected && expected == node && of_device_is_available(expected);

	of_node_put(expected);
	return match;
}

#define UKE_OCP_RSC "/soc/rsc@17a00000/drv@2"
#define UKE_OCP_VRM "qcom,rpmh-vrm-regulator"
#define UKE_OCP_ARC "qcom,rpmh-arc-regulator"

struct uke_ocp_route {
	u16 ppid;
	const char *name;
	const char *resource;
	const char *compatible;
};

static const struct uke_ocp_route uke_routes[] = {
	{ 0x19b, "pmxr2230_s1", "smpb1", UKE_OCP_VRM },
	{ 0x19e, "pmxr2230_s2", "smpb2", UKE_OCP_VRM },
	{ 0x1a1, "pmxr2230_s3", "smpb3", UKE_OCP_VRM },
	{ 0x1a4, "pmxr2230_s4_level", "gfx.lvl", UKE_OCP_ARC },
	{ 0x1c2, "pmxr2230_l2", "ldob2", UKE_OCP_VRM },
	{ 0x1c3, "pmxr2230_l3", "ldob3", UKE_OCP_VRM },
	{ 0x1c4, "pmxr2230_l4", "ldob4", UKE_OCP_VRM },
	{ 0x1c5, "pmxr2230_l5", "ldob5", UKE_OCP_VRM },
	{ 0x1c7, "pmxr2230_l7", "ldob7", UKE_OCP_VRM },
	{ 0x1c8, "pmxr2230_l8", "ldob8", UKE_OCP_VRM },
	{ 0x1cb, "pmxr2230_l11", "ldob11", UKE_OCP_VRM },
	{ 0x1cc, "pmxr2230_l12", "ldob12", UKE_OCP_VRM },
	{ 0x1d0, "pmxr2230_l16", "ldob16", UKE_OCP_VRM },
	{ 0x1d1, "pmxr2230_l17", "ldob17", UKE_OCP_VRM },
	{ 0x1d2, "pmxr2230_l18", "ldob18", UKE_OCP_VRM },
	{ 0x1d4, "pmxr2230_l20", "ldob20", UKE_OCP_VRM },
	{ 0x1d6, "pmxr2230_l22", "ldob22", UKE_OCP_VRM },
	{ 0x1d7, "pmxr2230_l23", "ldob23", UKE_OCP_VRM },
	{ 0x1e4, "pmxr2230_bob", "bobb1", UKE_OCP_VRM },
	{ 0x29b, "pm_v6c_s1_level", "cx.lvl", UKE_OCP_ARC },
	{ 0x29e, "pm_v6c_s2_level", "nsp.lvl", UKE_OCP_ARC },
	{ 0x2a4, "pm_v6c_s4_level", "mss.lvl", UKE_OCP_ARC },
	{ 0x2aa, "pm_v6c_s6_level", "mxc.lvl", UKE_OCP_ARC },
	{ 0x2c1, "pm_v8_l1", "ldod1", UKE_OCP_VRM },
	{ 0x2c2, "pm_v8_l2_level", "lcx.lvl", UKE_OCP_ARC },
	{ 0x2c3, "pm_v8_l3", "ldod3", UKE_OCP_VRM },
	{ 0x3aa, "pm_v8_s6_level", "mmcx.lvl", UKE_OCP_ARC },
	{ 0x3b0, "pm_v8_s8_level", "mx.lvl", UKE_OCP_ARC },
	{ 0x49b, "pmr735a_s1", "smpe1", UKE_OCP_VRM },
	{ 0x49e, "pmr735a_s2", "smpe2", UKE_OCP_VRM },
	{ 0x4a1, "pmr735a_s3", "smpe3", UKE_OCP_VRM },
	{ 0x4c6, "pmr735a_l6", "ldoe6", UKE_OCP_VRM },
	{ 0x4c7, "pmr735a_l7", "ldoe7", UKE_OCP_VRM },
	{ 0x89b, "pmg1110_i_s1_level", "ebi.lvl", UKE_OCP_ARC },
};

static const char *uke_ocp_route(struct device_node *np, u16 ppid)
{
	const struct uke_ocp_route *route;
	struct device_node *target, *provider, *rsc;
	const char *name, *resource;
	char key[24];
	unsigned int i;
	bool valid;

	if (!ppid)
		return "empty";
	/* Cliffs defines both C and D supplies under each of these IDs. */
	if (ppid >= 0x2c1 && ppid <= 0x2c3)
		return "ambiguous";
	for (i = 0; i < ARRAY_SIZE(uke_routes); i++)
		if (ppid == uke_routes[i].ppid)
			break;
	if (i == ARRAY_SIZE(uke_routes))
		return "unknown";
	snprintf(key, sizeof(key), "periph-%03x-supply", ppid);
	if (of_property_count_u32_elems(np, key) != 1)
		return "unresolved";
	target = of_parse_phandle(np, key, 0);
	if (!target)
		return "unresolved";
	route = &uke_routes[i];
	provider = of_get_parent(target);
	rsc = of_get_parent(provider);
	/* The RPMh driver uses the parent resource, not the child label. */
	valid = uke_ocp_at(rsc, UKE_OCP_RSC) && of_device_is_available(provider) &&
		of_property_count_strings(provider, "compatible") == 1 &&
		of_device_is_compatible(provider, route->compatible) &&
		of_property_count_strings(provider, "qcom,resource-name") == 1 &&
		!of_property_read_string(provider, "qcom,resource-name", &resource) &&
		!strcmp(resource, route->resource) && of_device_is_available(target) &&
		of_property_count_strings(target, "regulator-name") == 1 &&
		!of_property_read_string(target, "regulator-name", &name) &&
		!strcmp(name, route->name);
	of_node_put(rsc);
	of_node_put(provider);
	of_node_put(target);
	return valid ? route->name : "unresolved";
}

static int uke_ocp_read(struct uke_ocp *ocp, u8 *data)
{
	size_t len;
	u8 *buf = nvmem_cell_read(ocp->cell, &len);

	if (IS_ERR(buf))
		return PTR_ERR(buf);
	if (len == UKE_OCP_BYTES)
		memcpy(data, buf, len);
	kfree(buf);
	return len == UKE_OCP_BYTES ? 0 : -EPROTO;
}

static ssize_t uke_ocp_history_show(struct device *dev, struct device_attribute *attr,
				    char *buf)
{
	struct uke_ocp *ocp = dev_get_drvdata(dev);
	u8 first[UKE_OCP_BYTES], second[UKE_OCP_BYTES];
	unsigned int i;
	u64 events;
	int len, ret;

	events = atomic64_read(&ocp->events);
	ret = uke_ocp_read(ocp, first);
	if (ret)
		return ret;
	ret = uke_ocp_read(ocp, second);
	if (ret)
		return ret;
	if (events != atomic64_read(&ocp->events) || memcmp(first, second, sizeof(first)))
		return -EAGAIN;

	len = sysfs_emit(buf, "1 %u %llu\n", ocp->listening, events);
	for (i = 0; i < UKE_OCP_BYTES; i += 2) {
		u16 ppid = ((first[i] & 0xf0) << 4) | first[i + 1];

		len += sysfs_emit_at(buf, len, "%u %03x %u %s\n", i / 2, ppid,
				     first[i] & 7, uke_ocp_route(dev->of_node, ppid));
	}
	if (events != atomic64_read(&ocp->events))
		return -EAGAIN;
	return len;
}
static DEVICE_ATTR_ADMIN_RO(uke_ocp_history);

static struct attribute *uke_ocp_attrs[] = {
	&dev_attr_uke_ocp_history.attr,
	NULL
};
ATTRIBUTE_GROUPS(uke_ocp);

static irqreturn_t uke_ocp_irq(int irq, void *data)
{
	struct uke_ocp *ocp = data;

	atomic64_inc(&ocp->events);
	sysfs_notify(&ocp->dev->kobj, NULL, "uke_ocp_history");
	return IRQ_HANDLED;
}

static bool uke_ocp_graph(struct device_node *np)
{
	struct device_node *cell, *bank, *bus;
	u32 reg[2], irq[4], base;
	bool valid;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !uke_ocp_at(np, "/soc/regulator-ocp-notifier") ||
	    of_property_count_strings(np, "nvmem-cell-names") != 1 ||
	    of_property_match_string(np, "nvmem-cell-names", "ocp_log") != 0 ||
	    of_property_count_u32_elems(np, "nvmem-cells") != 1 ||
	    of_property_count_u32_elems(np, "interrupt-parent") != 1 ||
	    of_property_present(np, "interrupts-extended") ||
	    of_property_count_u32_elems(np, "interrupts") != 4 ||
	    of_property_read_u32_array(np, "interrupts", irq, 4) ||
	    irq[0] || irq[1] != 0x71 || irq[2] != 1 || irq[3] != IRQ_TYPE_EDGE_RISING)
		return false;

	cell = of_parse_phandle(np, "nvmem-cells", 0);
	bank = of_get_parent(cell);
	bus = of_parse_phandle(np, "interrupt-parent", 0);
	valid = uke_ocp_at(bus, UKE_OCP_BUS) && uke_ocp_at(bank, UKE_OCP_BANK) &&
		of_device_is_compatible(bank, "qcom,spmi-sdam") &&
		of_property_count_u32_elems(bank, "reg") == 1 &&
		!of_property_read_u32(bank, "reg", &base) && base == 0x7000 &&
		uke_ocp_at(cell, UKE_OCP_CELL) && !of_property_present(cell, "bits") &&
		of_property_count_u32_elems(cell, "reg") == 2 &&
		!of_property_read_u32_array(cell, "reg", reg, 2) &&
		reg[0] == 0x76 && reg[1] == UKE_OCP_BYTES;
	of_node_put(bus);
	of_node_put(bank);
	of_node_put(cell);
	return valid;
}

static int uke_ocp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct uke_ocp *ocp;
	int irq, ret;

	if (!uke_ocp_graph(dev->of_node))
		return -ENODEV;
	ocp = devm_kzalloc(dev, sizeof(*ocp), GFP_KERNEL);
	if (!ocp)
		return -ENOMEM;
	ocp->dev = dev;
	ocp->cell = devm_nvmem_cell_get(dev, "ocp_log");
	if (IS_ERR(ocp->cell))
		return dev_err_probe(dev, PTR_ERR(ocp->cell), "OCP history cell unavailable\n");

	if (monitor) {
		irq = platform_get_irq(pdev, 0);
		if (irq < 0)
			return irq;
		if (irq_get_trigger_type(irq) != IRQ_TYPE_EDGE_RISING)
			return -EINVAL;
		ret = devm_request_threaded_irq(dev, irq, NULL, uke_ocp_irq,
						IRQF_ONESHOT, "uke-ocp", ocp);
		if (ret)
			return dev_err_probe(dev, ret, "OCP interrupt unavailable\n");
		ocp->listening = true;
	}
	platform_set_drvdata(pdev, ocp);
	return 0;
}

static const struct of_device_id uke_ocp_match[] = {
	{ .compatible = "qcom,regulator-ocp-notifier" },
	{}
};
MODULE_DEVICE_TABLE(of, uke_ocp_match);

static struct platform_driver uke_ocp_driver = {
	.probe = uke_ocp_probe,
	.driver = {
		.name = "uke-ocp",
		.of_match_table = uke_ocp_match,
		.dev_groups = uke_ocp_groups,
	},
};
module_platform_driver(uke_ocp_driver);

MODULE_DESCRIPTION("Xiaomi Uke PMK8550 regulator fault history");
MODULE_LICENSE("GPL");
