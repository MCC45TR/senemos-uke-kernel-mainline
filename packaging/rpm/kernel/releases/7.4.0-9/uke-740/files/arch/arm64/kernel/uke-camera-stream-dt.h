/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_CAMERA_STREAM_DT_H
#define UKE_CAMERA_STREAM_DT_H

#define UKE_STREAM_CAMSS "/soc/" UKE_CAMSS_NATIVE
#define UKE_REAR_STREAM_SENSOR "/soc/i2c@ac15000/i2c-bus@1/camera@10"
#define UKE_REAR_FLASH_CONTROLLER "/soc/qcom,spmi@c42d000/qcom,pmxr2230@1/led-controller@ee00"
#define UKE_REAR_FLASH_FDT_RESERVE 256
#define UKE_FRONT_STREAM_SENSOR UKE_FRONT_BUS "/camera@10"
#define UKE_REAR_STREAM_COMPATIBLE "xiaomi,uke-ov13b10"
#define UKE_REAR_ID_COMPATIBLE "xiaomi,uke-rear-camera-identify"
#define UKE_FRONT_STREAM_COMPATIBLE "xiaomi,uke-ov08d10"
#define UKE_FRONT_ID_COMPATIBLE "xiaomi,uke-front-camera-identify"
#define UKE_CSI2_DPHY 4
#define UKE_CAMERA_STREAM_RESERVE 2048

struct uke_camera_stream_route {
	const char *sensor;
	const char *identity;
	const char *compatible;
	const char *port;
	unsigned int phy;
	unsigned int lanes;
	unsigned int rotation;
	unsigned int orientation;
	unsigned int frequency_count;
	unsigned int frequencies[2];
};

/*
 * The OEM rotations (90 rear, 270 front) refer to the portrait orientation
 * of Android. Linux uses the landscape panel orientation, in which both
 * sensors are upside down.
 */
static const struct uke_camera_stream_route uke_camera_stream_routes[] = {
	{ UKE_REAR_STREAM_SENSOR, UKE_REAR_ID_COMPATIBLE, UKE_REAR_STREAM_COMPATIBLE,
	  "port@1", 1, 4, 180, 1, 2, { 560000000, 281600000 } },
	{ UKE_FRONT_STREAM_SENSOR, UKE_FRONT_ID_COMPATIBLE, UKE_FRONT_STREAM_COMPATIBLE,
	  "port@4", 4, 2, 180, 0, 2, { 360000000, 720000000 } },
};

static bool UKE_INIT uke_camera_stream_sensor(const void *fdt,
					      const struct uke_camera_stream_route *route)
{
	int node = fdt_path_offset(fdt, route->sensor);

	return uke_camss_available(fdt, node) &&
	       uke_front_bytes(fdt, node, "compatible", route->identity,
			       strlen(route->identity) + 1) &&
	       uke_front_u32(fdt, node, "reg", 0x10) &&
	       fdt_subnode_offset(fdt, node, "port") == -FDT_ERR_NOTFOUND &&
	       fdt_subnode_offset(fdt, node, "ports") == -FDT_ERR_NOTFOUND &&
	       !fdt_getprop(fdt, node, "orientation", NULL) &&
	       !fdt_getprop(fdt, node, "rotation", NULL);
}

static int UKE_INIT uke_camera_stream_endpoint(void *fdt, int port,
					       const struct uke_camera_stream_route *route,
					       unsigned int phandle, unsigned int remote,
					       bool sensor)
{
	const fdt32_t lanes[] = { 0, cpu_to_fdt32(1), cpu_to_fdt32(2), cpu_to_fdt32(3) };
	fdt64_t frequencies[ARRAY_SIZE(route->frequencies)];
	unsigned int i;
	int node, ret;

	node = fdt_add_subnode(fdt, port, "endpoint");
	if (node < 0)
		return node;
	if ((ret = fdt_setprop_u32(fdt, node, "phandle", phandle)) ||
	    (ret = fdt_setprop_u32(fdt, node, "remote-endpoint", remote)) ||
	    (ret = fdt_setprop_u32(fdt, node, "bus-type", UKE_CSI2_DPHY)))
		return ret;

	/* The SM7675 PHY numbers data wires separately from its dedicated clock. */
	ret = fdt_setprop(fdt, node, "data-lanes", lanes, route->lanes * sizeof(*lanes));
	if (ret || !sensor)
		return ret;
	for (i = 0; i < route->frequency_count; i++)
		frequencies[i] = cpu_to_fdt64(route->frequencies[i]);
	return fdt_setprop(fdt, node, "link-frequencies", frequencies,
			   route->frequency_count * sizeof(*frequencies));
}

static int UKE_INIT uke_camera_stream_route(void *fdt,
					   const struct uke_camera_stream_route *route,
					   unsigned int phandle)
{
	int ports, port, sensor, ret;

	ports = fdt_path_offset(fdt, UKE_STREAM_CAMSS "/ports");
	port = fdt_add_subnode(fdt, ports, route->port);
	if (port < 0)
		return port;
	if ((ret = fdt_setprop_u32(fdt, port, "reg", route->phy)) ||
	    (ret = uke_camera_stream_endpoint(fdt, port, route, phandle, phandle + 1, false)))
		return ret;

	sensor = fdt_path_offset(fdt, route->sensor);
	port = fdt_add_subnode(fdt, sensor, "port");
	if (port < 0)
		return port;
	if ((ret = uke_camera_stream_endpoint(fdt, port, route, phandle + 1, phandle, true)) ||
	    (ret = fdt_setprop_u32(fdt, sensor, "orientation", route->orientation)) ||
	    (ret = fdt_setprop_u32(fdt, sensor, "rotation", route->rotation)))
		return ret;

	return fdt_setprop_string(fdt, sensor, "compatible", route->compatible);
}

static int UKE_INIT uke_camera_link_rear_flash(void *fdt)
{
	const fdt32_t *channels;
	int rear, controller, lamp, len, ret;
	uint32_t phandle;

	rear = fdt_path_offset(fdt, UKE_REAR_STREAM_SENSOR);
	controller = fdt_path_offset(fdt, UKE_REAR_FLASH_CONTROLLER);
	if (!uke_camss_available(fdt, rear) ||
	    fdt_node_check_compatible(fdt, rear, UKE_REAR_STREAM_COMPATIBLE) ||
	    !uke_camss_available(fdt, controller) ||
	    fdt_node_check_compatible(fdt, controller, "qcom,pm8350c-flash-led"))
		return 0;

	lamp = fdt_subnode_offset(fdt, controller, "led-0");
	if (!uke_camss_available(fdt, lamp) || fdt_getprop(fdt, rear, "flash-leds", NULL) ||
	    fdt_getprop(fdt, lamp, "flash-max-microamp", NULL) ||
	    fdt_getprop(fdt, lamp, "flash-max-timeout-us", NULL))
		return 0;

	channels = fdt_getprop(fdt, lamp, "led-sources", &len);
	if (!channels || len != 2 * sizeof(*channels) ||
	    fdt32_to_cpu(channels[0]) != 1 || fdt32_to_cpu(channels[1]) != 4 ||
	    !uke_front_u32(fdt, lamp, "led-max-microamp", 20000) ||
	    !uke_front_bytes(fdt, lamp, "label", "uke:white:torch", sizeof("uke:white:torch")))
		return 0;

	/* Four cells and their property names fit without growing the blob. */
	if (fdt_totalsize(fdt) - fdt_off_dt_strings(fdt) - fdt_size_dt_strings(fdt) <
	    UKE_REAR_FLASH_FDT_RESERVE)
		return 0;

	phandle = fdt_get_phandle(fdt, lamp);
	if (phandle && fdt_node_offset_by_phandle(fdt, phandle) != lamp)
		return 0;
	if (!phandle) {
		ret = fdt_generate_phandle(fdt, &phandle);
		if (ret)
			return ret;
		ret = fdt_setprop_u32(fdt, lamp, "phandle", phandle);
		if (ret)
			return ret;
	}

	ret = fdt_setprop_u32(fdt, lamp, "flash-max-timeout-us", 300000);
	if (ret)
		return ret;
	ret = fdt_setprop_u32(fdt, lamp, "flash-max-microamp", 500000);
	if (ret)
		return ret;
	rear = fdt_path_offset(fdt, UKE_REAR_STREAM_SENSOR);
	return fdt_setprop_u32(fdt, rear, "flash-leds", phandle);
}

static int UKE_INIT uke_camera_stream_graph(void *fdt, bool rear, bool front)
{
	bool wanted[] = { rear, front };
	unsigned int i, enabled = 0;
	int camss, ports, ret;
	uint32_t phandle;

	if (fdt_node_check_compatible(fdt, 0, "xiaomi,uke") ||
	    fdt_node_check_compatible(fdt, 0, "qcom,sm7675"))
		return 0;
	camss = fdt_path_offset(fdt, UKE_STREAM_CAMSS);
	if (!uke_camss_available(fdt, camss) ||
	    !uke_front_bytes(fdt, camss, "compatible", "qcom,sm7675-camss",
			     sizeof("qcom,sm7675-camss")) ||
	    fdt_subnode_offset(fdt, camss, "ports") != -FDT_ERR_NOTFOUND ||
	    fdt_totalsize(fdt) - fdt_off_dt_strings(fdt) - fdt_size_dt_strings(fdt) <
	    UKE_CAMERA_STREAM_RESERVE)
		return 0;
	for (i = 0; i < ARRAY_SIZE(wanted); i++) {
		wanted[i] = wanted[i] && uke_camera_stream_sensor(fdt, &uke_camera_stream_routes[i]);
		enabled += wanted[i];
	}
	if (!enabled || fdt_generate_phandle(fdt, &phandle) ||
	    phandle > FDT_MAX_PHANDLE - (2 * enabled - 1))
		return 0;

	ports = fdt_add_subnode(fdt, camss, "ports");
	if (ports < 0)
		return ports;
	if ((ret = fdt_setprop_u32(fdt, ports, "#address-cells", 1)) ||
	    (ret = fdt_setprop_u32(fdt, ports, "#size-cells", 0)))
		return ret;
	for (i = 0; i < ARRAY_SIZE(wanted); i++) {
		if (!wanted[i])
			continue;
		ret = uke_camera_stream_route(fdt, &uke_camera_stream_routes[i], phandle);
		if (ret)
			return ret;
		phandle += 2;
	}
	return 0;
}

#endif
