/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_CAMERA_ISP_CALIBRATION_DT_H
#define UKE_CAMERA_ISP_CALIBRATION_DT_H

static const struct {
	const char *node;
	unsigned int offset;
	unsigned int length;
} uke_isp_calibration_cells[] = {
	{ "white-balance@47", 71, 11 },
	{ "lens-shading@60", 96, 1774 },
	{ "phase-detect@eeb", 3819, 995 },
};

static bool UKE_INIT uke_isp_calibration_layout(const void *fdt, int layout)
{
	return !fdt_node_check_compatible(fdt, layout, "fixed-layout") &&
		uke_front_u32(fdt, layout, "#address-cells", 1) &&
		uke_front_u32(fdt, layout, "#size-cells", 1);
}

static int UKE_INIT uke_isp_link_calibration(void *fdt, const char *sensor_path,
					     const char *provider_path, bool rear)
{
	static const char names[] = "white-balance\0lens-shading\0phase-detect";
	fdt32_t handles[ARRAY_SIZE(uke_isp_calibration_cells)];
	unsigned int count = rear ? ARRAY_SIZE(uke_isp_calibration_cells) : 2;
	int sensor, provider, layout, cell, ret;
	uint32_t phandle;
	unsigned int i;

	sensor = fdt_path_offset(fdt, sensor_path);
	provider = fdt_path_offset(fdt, provider_path);
	if (!uke_camss_available(fdt, sensor) || !uke_camss_available(fdt, provider) ||
	    (rear && provider != sensor) ||
	    fdt_node_check_compatible(fdt, sensor, rear ? UKE_REAR_STREAM_COMPATIBLE :
						   UKE_FRONT_STREAM_COMPATIBLE))
		return 0;
	if (!rear &&
	    (fdt_node_check_compatible(fdt, provider, "atmel,24c64") ||
	     !uke_front_u32(fdt, provider, "reg", 0x51) ||
	     !uke_front_bytes(fdt, provider, "read-only", "", 0) ||
	     !uke_front_bytes(fdt, provider, "label", "uke-front-calibration",
			      sizeof("uke-front-calibration"))))
		return 0;
	if (fdt_getprop(fdt, sensor, "nvmem-cells", NULL) ||
	    fdt_getprop(fdt, sensor, "nvmem-cell-names", NULL))
		return 0;

	layout = fdt_subnode_offset(fdt, provider, "nvmem-layout");
	if (layout >= 0) {
		if (!uke_isp_calibration_layout(fdt, layout))
			return 0;
		for (i = 0; i < count; i++)
			if (fdt_subnode_offset(fdt, layout, uke_isp_calibration_cells[i].node) !=
			    -FDT_ERR_NOTFOUND)
				return 0;
	} else if (layout != -FDT_ERR_NOTFOUND) {
		return layout;
	}
	if (fdt_totalsize(fdt) - fdt_off_dt_strings(fdt) - fdt_size_dt_strings(fdt) < 1024)
		return 0;

	ret = fdt_generate_phandle(fdt, &phandle);
	if (ret || phandle > FDT_MAX_PHANDLE - (count - 1))
		return ret ?: -FDT_ERR_NOPHANDLES;
	if (layout < 0) {
		layout = fdt_add_subnode(fdt, provider, "nvmem-layout");
		if (layout < 0)
			return layout;
		ret = fdt_setprop_string(fdt, layout, "compatible", "fixed-layout");
		if (!ret)
			ret = fdt_setprop_u32(fdt, layout, "#address-cells", 1);
		if (!ret)
			ret = fdt_setprop_u32(fdt, layout, "#size-cells", 1);
		if (ret)
			return ret;
	}
	for (i = 0; i < count; i++) {
		const fdt32_t extent[] = {
			cpu_to_fdt32(uke_isp_calibration_cells[i].offset),
			cpu_to_fdt32(uke_isp_calibration_cells[i].length),
		};

		cell = fdt_add_subnode(fdt, layout, uke_isp_calibration_cells[i].node);
		if (cell < 0)
			return cell;
		ret = fdt_setprop(fdt, cell, "reg", extent, sizeof(extent));
		if (!ret)
			ret = fdt_setprop_u32(fdt, cell, "phandle", phandle + i);
		if (ret)
			return ret;
		handles[i] = cpu_to_fdt32(phandle + i);
	}

	sensor = fdt_path_offset(fdt, sensor_path);
	ret = fdt_setprop(fdt, sensor, "nvmem-cells", handles, count * sizeof(*handles));
	if (ret)
		return ret;
	return fdt_setprop(fdt, sensor, "nvmem-cell-names", names,
			   rear ? sizeof(names) : sizeof("white-balance\0lens-shading"));
}

#endif
