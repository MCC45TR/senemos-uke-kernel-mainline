// SPDX-License-Identifier: GPL-2.0-only
/* PC adapter for the unmodified boot transformation. Never emit bootargs or RAM. */
#include <libfdt.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/kconfig.h>

#define __KERNEL__
#define __init
#define __initdata
#define __initconst
#define __aligned(x) __attribute__((aligned(x)))
#define __ro_after_init
#define __pa_symbol(x) ((uintptr_t)(x))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ELFNOTE64(...)
#define COMMAND_LINE_SIZE 4096
#define pr_info(...)
#define pr_notice(...)
#define pr_warn(...) fprintf(stderr, __VA_ARGS__)
#define pr_crit(...) fprintf(stderr, __VA_ARGS__)
#define cpu_relax() exit(2)
typedef uintptr_t phys_addr_t;
typedef uint32_t u32;
#include "uke-abl.c"
/* Replay the second, bootconfig-dependent identity pass. The adapters below
 * only expose compatible matching, node lookup and property writes to libfdt.
 */
struct xbc_node { int unused; };
struct device_node { int offset; };
struct property { const char *name; int length; const void *value; };
static char hardware_sku[16], product_sku[16];

static const char *xbc_find_value(const char *key, struct xbc_node **node)
{
	static struct xbc_node scalar;
	const char *value;

	if (!strcmp(key, "androidboot.hardware.sku"))
		value = hardware_sku;
	else if (!strcmp(key, "androidboot.product.hardware.sku"))
		value = product_sku;
	else
		return NULL;
	if (!strcmp(value, "-"))
		return NULL;
	*node = &scalar;
	return value;
}

static struct device_node *of_find_node_by_path(const char *path)
{
	static struct device_node dev;

	dev.offset = fdt_path_offset(uke_fdt, path);
	return dev.offset < 0 ? NULL : &dev;
}

static int of_update_property(struct device_node *dev, struct property *prop)
{
	return fdt_setprop(uke_fdt, dev->offset, prop->name, prop->value, prop->length);
}

#define xbc_node_is_array(node) false
#define of_machine_is_compatible(c) (!fdt_node_check_compatible(uke_fdt, 0, (c)))
#define of_device_is_compatible(n, c) (!fdt_node_check_compatible(uke_fdt, (n)->offset, (c)))
#define of_node_put(node) ((void)(node))
#define arch_initcall(fn)
#include "uke-identity.c"
#undef __KERNEL__

static unsigned char base[UKE_FDT_CAPACITY] __aligned(8);
static unsigned char overlay[UKE_FDT_CAPACITY] __aligned(8);
static unsigned char input[UKE_FDT_CAPACITY] __aligned(8);
static void require(int ok, const char *reason)
{
	if (!ok) {
		fprintf(stderr, "ABL replay rejected: %s\n", reason);
		exit(1);
	}
}

#ifdef UKE_CAMERA_PROFILES
#include "pc-abl-camera.h"
#endif

static void read_tree(const char *path, void *tree)
{
	FILE *f = fopen(path, "rb");
	size_t n;

	require(f != NULL, "tree open");
	n = fread(tree, 1, UKE_FDT_CAPACITY, f);
	require(feof(f) && !ferror(f) && n >= sizeof(struct fdt_header) &&
		!fdt_check_full(tree, n) && fdt_totalsize(tree) == n, "tree size or structure");
	fclose(f);
}

static void inventory(const char *stage, const void *tree)
{
	int node, bytes, index, len;
	char path[1024];
	const char *compat, *state;
	const fdt32_t *pins;

	for (node = fdt_next_node(tree, -1, NULL); node >= 0;
	     node = fdt_next_node(tree, node, NULL)) {
		compat = fdt_getprop(tree, node, "compatible", &bytes);
		if (!compat || !bytes)
			continue;
		require(!fdt_get_path(tree, node, path, sizeof(path)), "node path");
		require(!strpbrk(path, "\t\n\r"), "path character");
		state = fdt_getprop(tree, node, "status", &len);
		if (!state)
			state = "okay";
		else
			require(len > 1 && state[len - 1] == 0 &&
				!strpbrk(state, "\t\n\r"), "status");
		printf("%s\t%s\t", stage, path);
		for (index = 0; index < bytes; index += len + 1) {
			len = strnlen(compat + index, bytes - index);
			require(len && len < bytes - index &&
				!strpbrk(compat + index, "|\t\n\r"), "compatible list");
			printf("%s%s", index ? "|" : "", compat + index);
		}
		printf("\t%s\t", state);
		pins = fdt_getprop(tree, node, "state-gpios", &len);
		if (pins && (!strcmp(path, "/hall-lid") || !strcmp(path, "/hall-tablet-mode"))) {
			require(len == 12 && fdt_node_offset_by_phandle(tree, fdt32_to_cpu(pins[0])) ==
				fdt_path_offset(tree, "/soc/pinctrl@f000000"), "Hall GPIO supplier");
			printf("%08x%08x\n", fdt32_to_cpu(pins[1]), fdt32_to_cpu(pins[2]));
		} else {
			puts("-");
		}
	}
	require(node == -FDT_ERR_NOTFOUND && !ferror(stdout), "inventory");
}

int main(int argc, char **argv)
{
	const char *const properties[] = {
		"model", "compatible", "qcom,board-id", "qcom,msm-id",
		"qcom,pmic-id", "qcom,pmic-id-size", "xiaomi,miboard-id",
	};
	char line[1024], panel[128], splash[33], boot[17], kernel[96];
	unsigned char reg[16];
	unsigned int soc;
	int n, pos;
	phys_addr_t physical = 0;
	FILE *live;

	require(argc == 4, "arguments");
	read_tree(argv[1], base);
	read_tree(argv[2], overlay);
	live = fopen(argv[3], "r");
	require(live && fgets(line, sizeof(line), live) &&
		sscanf(line, "uke-abl-v1 %95s %16[0-9a-f] %u %127s %32[0-9a-f]%n",
		       kernel, boot, &soc, panel, splash, &pos) == 5 &&
		strlen(splash) == 32 && strlen(boot) == 16 && !strcmp(line + pos, "\n"),
		"live header");
	const fdt32_t *id = fdt_getprop(base, 0, "qcom,msm-id", &n);
	require(id && n == 8 && fdt32_to_cpu(*id) == soc, "SoC selector");
	for (int i = 0; i < 16; i++)
		require(sscanf(splash + i * 2, "%2hhx", reg + i) == 1, "splash field");
	require(!fdt_open_into(base, input, sizeof(input)), "base expansion");
	for (size_t i = 0; i < ARRAY_SIZE(properties); i++) {
		const void *v = fdt_getprop(overlay, 0, properties[i], &n);

		require(v && n > 0 && !fdt_setprop(input, 0, properties[i], v, n),
			"board metadata");
	}
	require(!fdt_overlay_apply(input, overlay), "stock overlay");
	n = fdt_path_offset(input, "/chosen");
	require(n >= 0 && !fdt_setprop_string(input, n, "bootargs", panel), "panel selector");
	n = fdt_path_offset(input, "/reserved-memory/splash_region");
	require(n >= 0 && !fdt_setprop(input, n, "reg", reg, sizeof(reg)), "splash");
	require(!fdt_pack(input), "packing");
	memcpy(base, input, fdt_totalsize(input));
	require(uke_abl_prepare_fdt(input, fdt_totalsize(input), &physical) == uke_fdt &&
		physical == (uintptr_t)uke_fdt, "board admission");
	require(!memcmp(base, input, fdt_totalsize(base)), "input mutation");
	require(!fdt_check_full(uke_fdt, fdt_totalsize(uke_fdt)), "output structure");
	fprintf(stderr, "Replayed %u bytes to %u bytes\n", fdt_totalsize(base), fdt_totalsize(uke_fdt));
	inventory("stock", base);
	inventory("early", uke_fdt);
	require(fgets(line, sizeof(line), live) &&
		sscanf(line, "sku\t%15s\t%15s%n", hardware_sku, product_sku, &pos) == 2 &&
		!strcmp(line + pos, "\n"), "SKU record");
	require(!fdt_open_into(uke_fdt, uke_fdt, sizeof(uke_fdt)) &&
		!uke_identity_init() && !fdt_pack(uke_fdt), "SKU transformation");
	const char *model = fdt_getprop(uke_fdt, 0, "model", &n);
	require(model && n == sizeof("POCO Pad X1") && !memcmp(model, "POCO Pad X1", n),
		"fitted POCO SKU");
	inventory("prepared", uke_fdt);
#ifdef UKE_CAMERA_PROFILES
	check_camera_resources(uke_fdt);
#endif
	fclose(live);
	return 0;
}
