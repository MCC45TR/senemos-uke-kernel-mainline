// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 * Manually loaded, read-only Uke CPUCP MEMLAT/C1DCVS/PERFSTAT diagnostic.
 * Qualcomm protocol source: MiCode 5712080a and July 2026 RFC patch 03/10.
 * No configuration, start, stop, log flush or automatic module loading.
 */
#include <linux/bitfield.h>
#include <linux/device.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/overflow.h>
#include <linux/of.h>
#include <linux/scmi_protocol.h>
#include <linux/string.h>
#include <linux/utsname.h>
#include <generated/utsrelease.h>
#include <asm/cpufeature.h>
#include "protocols.h"

#define UKE_MEMLAT_PROTOCOL 0x80
#define UKE_MEMLAT_ALGO 0x4d454d4c4154ULL
#define UKE_MEMLAT_DDR 0
#define UKE_MEMLAT_GET_ADAPTIVE_CUR_FREQ 22
#define UKE_MEMLAT_GET_FREQ 35
#define UKE_MEMLAT_GET_TIMESTAMP 38
#define UKE_C1DCVS_ALGO 0x433144435653ULL
#define UKE_C1DCVS_GET_ENABLE 1
/* MiCode 5712080a drivers/soc/qcom/dcvs/dynpf_scmi.c, SCMI_DGP. */
#define UKE_DYNPF_ALGO 0x53434d495f444750ULL
#define UKE_DYNPF_GET_ENABLE 1
#define UKE_MPAM_ALGO 0x4d50414d4558544eULL
#define UKE_MPAM_GET_PORTION 1
/* The Xiaomi OEM driver encodes this tag as a decimal literal. */
#define UKE_PERFSTAT_ALGO 5045524653544154ULL
#define UKE_PERFSTAT_GET_ATTRIBUTES 2
#define UKE_PERFSTAT_TABLE_MIN 20
#define UKE_PERFSTAT_TABLE_MAX (64U * 1024)

struct uke_perfstat_attributes {
	__le32 attributes;
	__le32 address_low;
	__le32 address_high;
	__le32 table_size;
};

struct uke_memlat_header {
	__le32 reserved, algo_low, algo_high, parameter;
};

static int query_rc = -EINPROGRESS;
module_param(query_rc, int, 0444);
MODULE_PARM_DESC(query_rc, "First timestamp GET result; zero is not policy acceptance");
static int c1dcvs_rc = -EINPROGRESS;
module_param(c1dcvs_rc, int, 0444);
MODULE_PARM_DESC(c1dcvs_rc, "C1DCVS enable GET result; no setting is changed");
static int c1dcvs_enabled = -1;
module_param(c1dcvs_enabled, int, 0444);
MODULE_PARM_DESC(c1dcvs_enabled, "Observed C1DCVS enable bit, or -1 when unknown");
static bool perfstat_only;
module_param(perfstat_only, bool, 0400);
MODULE_PARM_DESC(perfstat_only, "Query only the OEM PERFSTAT shared table descriptor");
static int perfstat_rc = -EINPROGRESS;
module_param(perfstat_rc, int, 0400);
MODULE_PARM_DESC(perfstat_rc, "Result of the PERFSTAT descriptor query");
static uint perfstat_table_bytes;
module_param(perfstat_table_bytes, uint, 0400);
MODULE_PARM_DESC(perfstat_table_bytes, "Validated descriptor size in bytes");
static bool dcvs_only;
module_param(dcvs_only, bool, 0400);
MODULE_PARM_DESC(dcvs_only, "Expose on-demand C1DCVS, DynPF and MPAM reads");
static bool memlat_ddr_only;
module_param(memlat_ddr_only, bool, 0400);
MODULE_PARM_DESC(memlat_ddr_only, "Expose only the on-demand DDR adaptive frequency read");

static int uke_cpucp_get(const struct scmi_protocol_handle *ph, u64 algorithm, u32 parameter,
			 const void *request, size_t tx_len, void *reply, size_t rx_len)
{
	struct uke_memlat_header *header;
	struct scmi_xfer *transfer;
	int ret;

	if (!ph || !ph->xops || !reply ||
	    !((algorithm == UKE_MEMLAT_ALGO &&
	       ((parameter == UKE_MEMLAT_GET_TIMESTAMP && !tx_len && rx_len == 8) ||
		((parameter == UKE_MEMLAT_GET_FREQ ||
		  parameter == UKE_MEMLAT_GET_ADAPTIVE_CUR_FREQ) &&
		 request && tx_len == 12 && rx_len == 4))) ||
	      (algorithm == UKE_C1DCVS_ALGO && parameter == UKE_C1DCVS_GET_ENABLE &&
	       !tx_len && rx_len == 4) ||
	      (algorithm == UKE_DYNPF_ALGO && parameter == UKE_DYNPF_GET_ENABLE &&
	       !tx_len && rx_len == 4) ||
	      (algorithm == UKE_MPAM_ALGO && parameter == UKE_MPAM_GET_PORTION &&
	       request && tx_len == 4 && rx_len == 8 && !memchr_inv(request, 0, 4)) ||
	      (algorithm == UKE_PERFSTAT_ALGO && parameter == UKE_PERFSTAT_GET_ATTRIBUTES &&
	       !tx_len && rx_len == sizeof(struct uke_perfstat_attributes))))
		return -EINVAL;
	/* shmem_fetch_response() clips to capacity; retain an overlength sentinel. */
	ret = ph->xops->xfer_get_init(ph, 0x11, sizeof(*header) + tx_len,
				      rx_len + sizeof(__le32), &transfer);
	if (ret)
		return ret;
	header = transfer->tx.buf;
	header->reserved = 0;
	header->algo_low = cpu_to_le32(lower_32_bits(algorithm));
	header->algo_high = cpu_to_le32(upper_32_bits(algorithm));
	header->parameter = cpu_to_le32(parameter);
	if (tx_len)
		memcpy(header + 1, request, tx_len);
	ret = ph->xops->do_xfer(ph, transfer);
	if (!ret) {
		if (transfer->rx.len != rx_len)
			ret = -EPROTO;
		else
			memcpy(reply, transfer->rx.buf, rx_len);
	}
	ph->xops->xfer_put(ph, transfer);
	return ret;
}

static int uke_memlat_get(const struct scmi_protocol_handle *ph, u32 parameter,
			 const void *request, size_t tx_len, void *reply, size_t rx_len)
{
	return uke_cpucp_get(ph, UKE_MEMLAT_ALGO, parameter, request, tx_len, reply, rx_len);
}

static int uke_c1dcvs_get_enable(const struct scmi_protocol_handle *ph, __le32 *reply)
{
	__le32 value;
	int ret;

	if (!reply)
		return -EINVAL;
	ret = uke_cpucp_get(ph, UKE_C1DCVS_ALGO, UKE_C1DCVS_GET_ENABLE,
			    NULL, 0, &value, sizeof(value));
	if (ret)
		return ret;
	if (le32_to_cpu(value) > 1)
		return -EPROTO;
	*reply = value;
	return 0;
}

static int uke_perfstat_get_size(const struct scmi_protocol_handle *ph, u32 *size)
{
	struct uke_perfstat_attributes table;
	u32 length;
	u64 address, last;
	int ret;

	if (!size)
		return -EINVAL;

	ret = uke_cpucp_get(ph, UKE_PERFSTAT_ALGO, UKE_PERFSTAT_GET_ATTRIBUTES,
			    NULL, 0, &table, sizeof(table));
	if (ret)
		return ret;

	length = le32_to_cpu(table.table_size);
	address = le32_to_cpu(table.address_low) |
		  ((u64)le32_to_cpu(table.address_high) << 32);
	if (!address || address % 4 || length % 4 ||
	    length < UKE_PERFSTAT_TABLE_MIN || length > UKE_PERFSTAT_TABLE_MAX ||
	    check_add_overflow(address, (u64)length - 1, &last))
		return -EPROTO;

	/* A valid descriptor has not established Linux ownership of its range. */
	*size = length;
	return 0;
}

static int uke_cpucp_version_get(const struct scmi_protocol_handle *ph, u32 *version)
{
	struct scmi_xfer *transfer;
	__le32 value;
	int ret;

	if (!ph || !ph->xops || !version)
		return -EINVAL;
	ret = ph->xops->xfer_get_init(ph, 0, 0, 2 * sizeof(value), &transfer);
	if (ret)
		return ret;
	ret = ph->xops->do_xfer(ph, transfer);
	if (!ret) {
		if (transfer->rx.len != sizeof(value)) {
			ret = -EPROTO;
		} else {
			memcpy(&value, transfer->rx.buf, sizeof(value));
			*version = le32_to_cpu(value);
		}
	}
	ph->xops->xfer_put(ph, transfer);
	return ret;
}

struct uke_memlat_probe_ops {
	int (*get)(const struct scmi_protocol_handle *, u32, const void *, size_t, void *, size_t);
	int (*get_c1dcvs_enable)(const struct scmi_protocol_handle *, __le32 *);
	int (*get_perfstat_size)(const struct scmi_protocol_handle *, u32 *);
};

static const struct uke_memlat_probe_ops uke_memlat_ops = {
	.get = uke_memlat_get,
	.get_c1dcvs_enable = uke_c1dcvs_get_enable,
	.get_perfstat_size = uke_perfstat_get_size,
};

static int uke_memlat_protocol_init(const struct scmi_protocol_handle *ph)
{
	u32 version;
	int ret = uke_cpucp_version_get(ph, &version);

	if (ret)
		return ret;
	dev_info(ph->dev, "Uke CPUCP observed vendor protocol version 0x%x\n", version);
	return version == 0x10000 ? 0 : -EPROTONOSUPPORT;
}

static const struct scmi_protocol uke_memlat_protocol = {
	.id = UKE_MEMLAT_PROTOCOL,
	.owner = THIS_MODULE,
	.instance_init = uke_memlat_protocol_init,
	.ops = &uke_memlat_ops,
	.vendor_id = "Qualcomm",
	.supported_version = 0x10000,
	/* Legacy 0x10 is SET, not a standard version-negotiation message. */
	.no_version_negotiation = true,
};

static ssize_t memlat_ddr_adaptive_freq_raw_show(struct device *dev,
						struct device_attribute *attr, char *buf)
{
	const struct scmi_protocol_handle *ph = dev_get_drvdata(dev);
	const __le32 request[3] = { cpu_to_le32(UKE_MEMLAT_DDR), 0, 0 };
	__le32 frequency;
	int ret;

	ret = uke_memlat_get(ph, UKE_MEMLAT_GET_ADAPTIVE_CUR_FREQ,
			     request, sizeof(request), &frequency, sizeof(frequency));
	if (ret)
		return ret;

	return sysfs_emit(buf, "%u\n", le32_to_cpu(frequency));
}
static DEVICE_ATTR_ADMIN_RO(memlat_ddr_adaptive_freq_raw);

static struct attribute *uke_memlat_ddr_attrs[] = {
	&dev_attr_memlat_ddr_adaptive_freq_raw.attr,
	NULL,
};

static const struct attribute_group uke_memlat_ddr_group = {
	.attrs = uke_memlat_ddr_attrs,
};

/* A DT declaration permits a query. Only firmware can confirm support. */
static bool uke_dcvs_present(const char *compatible)
{
	struct device_node *node = of_find_compatible_node(NULL, NULL, compatible);
	bool available = node && of_device_is_available(node);

	of_node_put(node);
	return available;
}

static ssize_t c1dcvs_enabled_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	__le32 value;
	int ret;

	if (!uke_dcvs_present("qcom,c1dcvs-v2"))
		return -ENODEV;
	ret = uke_c1dcvs_get_enable(dev_get_drvdata(dev), &value);
	if (ret)
		return ret;

	return sysfs_emit(buf, "%u\n", le32_to_cpu(value));
}
static DEVICE_ATTR_ADMIN_RO(c1dcvs_enabled);

static ssize_t dynpf_enable_raw_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	__le32 value;
	int ret;

	if (!uke_dcvs_present("qcom,dynpf"))
		return -ENODEV;
	ret = uke_cpucp_get(dev_get_drvdata(dev), UKE_DYNPF_ALGO, UKE_DYNPF_GET_ENABLE,
			    NULL, 0, &value, sizeof(value));
	if (ret)
		return ret;

	/* The OEM getter reports a u32 without defining the upper bits. */
	return sysfs_emit(buf, "%u\n", le32_to_cpu(value));
}
static DEVICE_ATTR_ADMIN_RO(dynpf_enable_raw);

/* Use the common arm64 feature cache. Never read a system register here. */
static int uke_mpam_version(u32 *major, u32 *minor)
{
	u64 pfr0, pfr1;

	if (!system_supports_mpam())
		return -EOPNOTSUPP;
	pfr0 = read_sanitised_ftr_reg(SYS_ID_AA64PFR0_EL1);
	pfr1 = read_sanitised_ftr_reg(SYS_ID_AA64PFR1_EL1);
	*major = FIELD_GET(ID_AA64PFR0_EL1_MPAM, pfr0);
	*minor = FIELD_GET(ID_AA64PFR1_EL1_MPAM_frac, pfr1);
	if ((!*major && !*minor) || *major > 1 || *minor > 1)
		return -EPROTONOSUPPORT;
	return 0;
}

static ssize_t mpam_capabilities_show(struct device *dev, struct device_attribute *attr,
				      char *buf)
{
	u32 major, minor;
	u64 id;
	int ret;

	ret = uke_mpam_version(&major, &minor);
	if (ret)
		return ret;
	id = read_sanitised_ftr_reg(SYS_MPAMIDR_EL1);
	return sysfs_emit(buf, "cpu=%u.%u partid_max=%u pmg_max=%u\n", major, minor,
			  (u32)FIELD_GET(MPAMIDR_EL1_PARTID_MAX, id),
			  (u32)FIELD_GET(MPAMIDR_EL1_PMG_MAX, id));
}
static DEVICE_ATTR_ADMIN_RO(mpam_capabilities);

static ssize_t mpam_default_config_raw_show(struct device *dev, struct device_attribute *attr,
					    char *buf)
{
	const __le32 partid = 0;
	u32 major, minor;
	__le64 config;
	int ret;

	if (!uke_dcvs_present("qcom,mpam"))
		return -ENODEV;
	ret = uke_mpam_version(&major, &minor);
	if (ret)
		return ret;

	/* MiCode 5712080a mpam.c returns an opaque word for the default PARTID. */
	ret = uke_cpucp_get(dev_get_drvdata(dev), UKE_MPAM_ALGO, UKE_MPAM_GET_PORTION,
			    &partid, sizeof(partid), &config, sizeof(config));
	if (ret)
		return ret;
	return sysfs_emit(buf, "0x%016llx\n", le64_to_cpu(config));
}
static DEVICE_ATTR_ADMIN_RO(mpam_default_config_raw);

static ssize_t perfstat_bytes_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	u32 bytes;
	int ret = uke_perfstat_get_size(dev_get_drvdata(dev), &bytes);

	if (ret)
		return ret;
	return sysfs_emit(buf, "%u\n", bytes);
}
static DEVICE_ATTR_ADMIN_RO(perfstat_bytes);

/* Separate transactions bracketed by host boottime. Discard partial replies. */
static ssize_t dcvs_window_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	const struct scmi_protocol_handle *ph = dev_get_drvdata(dev);
	__le32 before, after, dynpf;
	u64 start;
	int ret;

	if (!uke_dcvs_present("qcom,c1dcvs-v2") || !uke_dcvs_present("qcom,dynpf"))
		return -ENODEV;
	start = ktime_get_boottime_ns();
	ret = uke_c1dcvs_get_enable(ph, &before);
	if (ret)
		return ret;
	ret = uke_cpucp_get(ph, UKE_DYNPF_ALGO, UKE_DYNPF_GET_ENABLE,
			    NULL, 0, &dynpf, sizeof(dynpf));
	if (ret)
		return ret;
	ret = uke_c1dcvs_get_enable(ph, &after);
	if (ret)
		return ret;
	if (before != after)
		return -EAGAIN;
	return sysfs_emit(buf, "start_ns=%llu end_ns=%llu c1dcvs=%u dynpf_raw=%u\n",
			  start, ktime_get_boottime_ns(), le32_to_cpu(before), le32_to_cpu(dynpf));
}
static DEVICE_ATTR_ADMIN_RO(dcvs_window);

static ssize_t protocol_version_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	u32 version;
	int ret = uke_cpucp_version_get(dev_get_drvdata(dev), &version);

	if (ret)
		return ret;
	if (version != uke_memlat_protocol.supported_version)
		return -EPROTONOSUPPORT;
	return sysfs_emit(buf, "%u.%u\n", version >> 16, version & 0xffff);
}
static DEVICE_ATTR_ADMIN_RO(protocol_version);

static struct attribute *uke_dcvs_attrs[] = {
	&dev_attr_protocol_version.attr,
	&dev_attr_perfstat_bytes.attr,
	&dev_attr_dcvs_window.attr,
	&dev_attr_c1dcvs_enabled.attr,
	&dev_attr_dynpf_enable_raw.attr,
	&dev_attr_mpam_capabilities.attr,
	&dev_attr_mpam_default_config_raw.attr,
	NULL,
};

static const struct attribute_group uke_dcvs_group = {
	.attrs = uke_dcvs_attrs,
};

static int uke_memlat_probe(struct scmi_device *sdev)
{
	const struct uke_memlat_probe_ops *ops;
	struct scmi_protocol_handle *ph;
	__le64 timestamp;
	__le32 request[3], frequency, enabled;
	int ret, i;

	if (!sdev->handle)
		return -EPROBE_DEFER;
	ops = sdev->handle->devm_protocol_get(sdev, UKE_MEMLAT_PROTOCOL, &ph);
	if (IS_ERR(ops)) {
		ret = PTR_ERR(ops);
		if (perfstat_only)
			perfstat_rc = ret;
		else
			query_rc = ret;
		return ret;
	}
	if (memlat_ddr_only || dcvs_only) {
		dev_set_drvdata(&sdev->dev, ph);
		/* Remove the attribute before the managed protocol reference. */
		return devm_device_add_group(&sdev->dev, dcvs_only ? &uke_dcvs_group :
					     &uke_memlat_ddr_group);
	}
	if (perfstat_only) {
		perfstat_rc = ops->get_perfstat_size(ph, &perfstat_table_bytes);
		dev_info(&sdev->dev, "PERFSTAT descriptor rc=%d size=%u\n",
			 perfstat_rc, perfstat_table_bytes);
		return 0;
	}

	query_rc = ops->get(ph, UKE_MEMLAT_GET_TIMESTAMP, NULL, 0, &timestamp, sizeof(timestamp));
	dev_info(&sdev->dev, "MEMLAT read-only timestamp rc=%d\n", query_rc);
	if (query_rc)
		return 0;
	c1dcvs_rc = ops->get_c1dcvs_enable(ph, &enabled);
	if (!c1dcvs_rc)
		c1dcvs_enabled = le32_to_cpu(enabled);
	dev_info(&sdev->dev, "C1DCVS read-only enable rc=%d enabled=%d\n",
		 c1dcvs_rc, c1dcvs_enabled);
	if (c1dcvs_rc == -ETIMEDOUT)
		return 0;
	for (i = 0; i < 4; i++) {
		request[0] = cpu_to_le32(i);
		request[1] = 0;
		request[2] = 0;
		ret = ops->get(ph, UKE_MEMLAT_GET_FREQ, request, sizeof(request),
			       &frequency, sizeof(frequency));
		dev_info(&sdev->dev, "MEMLAT read-only OEM hw=%d monitor=0 rc=%d frequency=%u\n",
			 i, ret, ret ? 0 : le32_to_cpu(frequency));
		if (ret == -ETIMEDOUT)
			break;
	}
	return 0;
}

static const struct scmi_device_id uke_memlat_ids[] = {
	{ UKE_MEMLAT_PROTOCOL, "uke-cpucp-observe" }, {}
};

static struct scmi_driver uke_memlat_driver = {
	.name = "uke-cpucp-observe",
	.probe = uke_memlat_probe,
	.id_table = uke_memlat_ids,
};

static int __init uke_memlat_init(void)
{
	int ret;

	if (strcmp(utsname()->release, UTS_RELEASE) ||
	    !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	if (memlat_ddr_only + perfstat_only + dcvs_only > 1)
		return -EINVAL;
	ret = scmi_protocol_register(&uke_memlat_protocol);
	if (ret)
		return ret;
	ret = scmi_register(&uke_memlat_driver);
	if (ret)
		scmi_protocol_unregister(&uke_memlat_protocol);
	return ret;
}

static void __exit uke_memlat_exit(void)
{
	scmi_unregister(&uke_memlat_driver);
	scmi_protocol_unregister(&uke_memlat_protocol);
}
module_init(uke_memlat_init);
module_exit(uke_memlat_exit);
MODULE_DESCRIPTION("Manually loaded Uke CPUCP MEMLAT/C1DCVS/PERFSTAT observer");
MODULE_LICENSE("GPL");
