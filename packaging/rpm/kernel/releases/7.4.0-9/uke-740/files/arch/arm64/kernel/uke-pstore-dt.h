/* SPDX-License-Identifier: MIT
 * Uke's admitted OEM 4 MiB reservation; never changes its address or extent.
 * Called only inside the exact-board ABL transform, on its private FDT copy.
 */
#ifndef UKE_PSTORE_DT_H
#define UKE_PSTORE_DT_H
static int UKE_INIT uke_pstore_u32(const void *fdt, int node,
				 const char *name, unsigned int wanted)
{
	int length;
	const fdt32_t *value = fdt_getprop(fdt, node, name, &length);
	return value && length == 4 && fdt32_to_cpu(*value) == wanted;
}

static int UKE_INIT uke_pstore_graph(void *fdt)
{
	const char *path = "/reserved-memory/ramoops_region";
	const fdt32_t *reg;
	int node, length, no_map_length, ret, converted;

	node = fdt_path_offset(fdt, path);
	if (node == -FDT_ERR_NOTFOUND)
		goto firmware_layout;
	if (node < 0)
		return node;
	ret = fdt_node_check_compatible(fdt, node, "ramoops");
	if (ret == 1 || ret == -FDT_ERR_NOTFOUND)
		goto firmware_layout;
	if (ret)
		return ret;
	reg = fdt_getprop(fdt, node, "reg", &length);
	if (!reg || length != 16 || fdt32_to_cpu(reg[0]) ||
	    fdt32_to_cpu(reg[1]) != 0xa7000000 || fdt32_to_cpu(reg[2]) ||
	    fdt32_to_cpu(reg[3]) != 0x400000 ||
	    !uke_pstore_u32(fdt, node, "console-size", 0x200000) ||
	    fdt_getprop(fdt, node, "ftrace-size", NULL) ||
	    fdt_getprop(fdt, node, "ecc-size", NULL) ||
	    fdt_getprop(fdt, node, "status", NULL))
		goto firmware_layout;
	converted = uke_pstore_u32(fdt, node, "record-size", 0x100000) &&
		uke_pstore_u32(fdt, node, "pmsg-size", 0x100000) &&
		uke_pstore_u32(fdt, node, "max-reason", 2);
	(void)fdt_getprop(fdt, node, "no-map", &no_map_length);
	if (converted && !no_map_length &&
	    uke_pstore_u32(fdt, node, "mem-type", 0))
		return 0;
	if (no_map_length != -FDT_ERR_NOTFOUND ||
	    !uke_pstore_u32(fdt, node, "mem-type", 2))
		goto firmware_layout;

	if (!converted) {
		if (fdt_getprop(fdt, node, "record-size", NULL) ||
		    fdt_getprop(fdt, node, "max-reason", NULL) ||
		    !uke_pstore_u32(fdt, node, "pmsg-size", 0x200000))
			goto firmware_layout;

		/* Keep 2 MiB console, 1 MiB panic/oops and 1 MiB pmsg. */
		ret = fdt_setprop_u32(fdt, node, "record-size", 0x100000);
		if (ret)
			return ret;
		ret = fdt_setprop_u32(fdt, node, "max-reason", 2);
		if (ret)
			return ret;
		ret = fdt_setprop_u32(fdt, node, "pmsg-size", 0x100000);
		if (ret)
			return ret;
	}

	/* Avoid a cached linear alias of the write-combined mapping. */
	ret = fdt_setprop(fdt, node, "no-map", NULL, 0);
	if (ret)
		return ret;
	return fdt_setprop_inplace_u32(fdt, node, "mem-type", 0);

firmware_layout:
	/* Crash logging is optional. Leave the whole OEM layout intact. */
	pr_notice("Uke ABL DT: using firmware ramoops layout\n");
	return 0;
}
#endif
