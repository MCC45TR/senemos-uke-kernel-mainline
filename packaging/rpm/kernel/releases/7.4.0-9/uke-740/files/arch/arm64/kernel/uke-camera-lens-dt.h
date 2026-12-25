/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_CAMERA_LENS_DT_H
#define UKE_CAMERA_LENS_DT_H

#define UKE_LENS_CCI "/soc/i2c@ac15000/i2c-bus@1"
#define UKE_LENS_NODE "lens@c"
#define UKE_LENS_DT_RESERVE 1024

static const struct {
	const char *path;
	const char *property;
	const char *name;
	unsigned int microvolt;
} uke_lens_rails[] = {
	{ "/soc/rsc@17a00000/drv@2/rpmh-regulator-bobb1/regulator-pmxr2230-bob1",
	  "vboost-supply", "pmxr2230_bob", 3296000 },
	{ "/soc/rsc@17a00000/drv@2/rpmh-regulator-ldob14/regulator-pmxr2230-l14",
	  "vaf-supply", "pmxr2230_l14", 2800000 },
	{ "/soc/rsc@17a00000/drv@2/rpmh-regulator-ldob20/regulator-pmxr2230-l20",
	  "vio-supply", "pmxr2230_l20", 1800000 },
};

static bool UKE_INIT uke_lens_read_phandles(const void *fdt, uint32_t *handles)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(uke_lens_rails); i++) {
		int node = fdt_path_offset(fdt, uke_lens_rails[i].path);
		const fdt32_t *min, *max;
		int len;

		if (!uke_camss_available(fdt, node) ||
		    !uke_front_bytes(fdt, node, "regulator-name", uke_lens_rails[i].name,
				     strlen(uke_lens_rails[i].name) + 1))
			return false;
		min = fdt_getprop(fdt, node, "regulator-min-microvolt", &len);
		if (!min || len != sizeof(*min) || fdt32_to_cpu(*min) > uke_lens_rails[i].microvolt)
			return false;
		max = fdt_getprop(fdt, node, "regulator-max-microvolt", &len);
		if (!max || len != sizeof(*max) || fdt32_to_cpu(*max) < uke_lens_rails[i].microvolt)
			return false;
		handles[i] = fdt_get_phandle(fdt, node);
		if (!handles[i] || fdt_node_offset_by_phandle(fdt, handles[i]) != node)
			return false;
	}
	return true;
}

static int UKE_INIT uke_lens_calibration_cell(void *fdt, int rear, uint32_t phandle)
{
	const fdt32_t extent[] = { cpu_to_fdt32(39), cpu_to_fdt32(29) };
	int layout, cell, ret;

	layout = fdt_add_subnode(fdt, rear, "nvmem-layout");
	if (layout < 0)
		return layout;
	ret = fdt_setprop_string(fdt, layout, "compatible", "fixed-layout");
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, layout, "#address-cells", 1);
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, layout, "#size-cells", 1);
	if (ret)
		return ret;
	cell = fdt_add_subnode(fdt, layout, "focus-calibration@27");
	if (cell < 0)
		return cell;
	ret = fdt_setprop(fdt, cell, "reg", extent, sizeof(extent));
	if (ret)
		return ret;
	return fdt_setprop_u32(fdt, cell, "phandle", phandle);
}

static int UKE_INIT uke_camera_link_rear_lens(void *fdt)
{
	uint32_t rails[ARRAY_SIZE(uke_lens_rails)], cell_phandle, lens_phandle;
	int cci, rear, child, lens, ret;
	unsigned int i;

	if (fdt_node_check_compatible(fdt, 0, "xiaomi,uke") ||
	    fdt_node_check_compatible(fdt, 0, "qcom,sm7675"))
		return 0;
	cci = fdt_path_offset(fdt, UKE_LENS_CCI);
	rear = fdt_path_offset(fdt, UKE_REAR_STREAM_SENSOR);
	if (!uke_camss_available(fdt, cci) || !uke_camss_available(fdt, rear) ||
	    !uke_front_u32(fdt, cci, "#address-cells", 1) ||
	    !uke_front_u32(fdt, cci, "#size-cells", 0) ||
	    fdt_node_check_compatible(fdt, rear, UKE_REAR_STREAM_COMPATIBLE) ||
	    fdt_subnode_offset(fdt, cci, UKE_LENS_NODE) != -FDT_ERR_NOTFOUND ||
	    fdt_subnode_offset(fdt, rear, "nvmem-layout") != -FDT_ERR_NOTFOUND ||
	    fdt_getprop(fdt, rear, "lens-focus", NULL) || !uke_lens_read_phandles(fdt, rails))
		return 0;
	if (fdt_totalsize(fdt) - fdt_off_dt_strings(fdt) - fdt_size_dt_strings(fdt) <
	    UKE_LENS_DT_RESERVE)
		return 0;

	fdt_for_each_subnode(child, fdt, cci) {
		if (uke_front_u32(fdt, child, "reg", 0x0c))
			return 0;
	}

	ret = fdt_generate_phandle(fdt, &cell_phandle);
	if (ret || cell_phandle >= FDT_MAX_PHANDLE)
		return ret ?: -FDT_ERR_NOPHANDLES;
	lens_phandle = cell_phandle + 1;
	ret = uke_lens_calibration_cell(fdt, rear, cell_phandle);
	if (ret)
		return ret;

	lens = fdt_add_subnode(fdt, cci, UKE_LENS_NODE);
	if (lens < 0)
		return lens;
	ret = fdt_setprop_string(fdt, lens, "status", "disabled");
	if (ret)
		return ret;
	ret = fdt_setprop_string(fdt, lens, "compatible", "xiaomi,uke-cn3927v");
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, lens, "reg", 0x0c);
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, lens, "phandle", lens_phandle);
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, lens, "nvmem-cells", cell_phandle);
	if (ret)
		return ret;
	ret = fdt_setprop_string(fdt, lens, "nvmem-cell-names", "focus");
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(uke_lens_rails); i++) {
		ret = fdt_setprop_u32(fdt, lens, uke_lens_rails[i].property, rails[i]);
		if (ret)
			return ret;
	}
	rear = fdt_path_offset(fdt, UKE_REAR_STREAM_SENSOR);
	ret = fdt_setprop_u32(fdt, rear, "lens-focus", lens_phandle);
	if (ret)
		return ret;
	lens = fdt_path_offset(fdt, UKE_LENS_CCI "/" UKE_LENS_NODE);
	return fdt_setprop_string(fdt, lens, "status", "okay");
}
#endif
