#!/usr/bin/bash
set -Eeuo pipefail
kernel=$(realpath -e "${1:?prepared kernel source}")
out=$(realpath -m "${2:?test output}")
mkdir -p "$out"
source="$kernel/arch/arm64/kernel/uke-hardware.h"
sed -n '/^static void UKE_INIT uke_hardware_link_panel_color(/,/^}/p' "$source" > "$out/fdt-source.inc"
cat > "$out/check.c" <<'C'
#include <assert.h>
#include <libfdt.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
#define UKE_INIT
#include "fdt-source.inc"

static const char panel[] = "/soc/display-subsystem@ae00000/dsi@ae94000/panel@0";
static const char sensor[] = "/firmware/ssc-sensors/color-temperature";
static const char reader[] = "/firmware/o82-ambient-color";

static void add(void *fdt, const char *parent, const char *child)
{
    const int node = fdt_path_offset(fdt, parent);
    assert(node >= 0 && fdt_add_subnode(fdt, node, child) >= 0);
}

static void config(void *fdt, const char *compatible, int add_color_sensor)
{
    assert(!fdt_create_empty_tree(fdt, 4096));
    add(fdt, "/", "firmware");
    add(fdt, "/firmware", "ssc-sensors");
    if (add_color_sensor)
        add(fdt, "/firmware/ssc-sensors", "color-temperature");
    add(fdt, "/", "soc");
    add(fdt, "/soc", "display-subsystem@ae00000");
    add(fdt, "/soc/display-subsystem@ae00000", "dsi@ae94000");
    add(fdt, "/soc/display-subsystem@ae00000/dsi@ae94000", "panel@0");
    assert(!fdt_setprop_string(fdt, fdt_path_offset(fdt, panel), "compatible", compatible));
}

static unsigned int property(const void *fdt, const char *path, const char *name)
{
    int length;
    const fdt32_t *value = fdt_getprop(fdt, fdt_path_offset(fdt, path), name, &length);

    assert(value && length == 4);
    return fdt32_to_cpu(*value);
}

int main(void)
{
    const char * const compatible[] = {"xiaomi,o82-36-02-0a", "xiaomi,o82-42-02-0b"};
    unsigned char fdt[4096] __attribute__((aligned(8)));

    for (unsigned int i = 0; i < 2; i++) {
        config(fdt, compatible[i], 1);
        uke_hardware_link_panel_color(fdt);
        const unsigned int input = property(fdt, panel, "xiaomi,ambient-color-input");
        const unsigned int provider = property(fdt, reader, "io-channels");
        assert(input && provider && input != provider);
        assert(fdt_node_offset_by_phandle(fdt, input) == fdt_path_offset(fdt, reader));
        assert(fdt_node_offset_by_phandle(fdt, provider) == fdt_path_offset(fdt, sensor));
        assert(!property(fdt, sensor, "#io-channel-cells"));
        assert(!fdt_getprop(fdt, fdt_path_offset(fdt, panel), "io-channels", NULL));
        uke_hardware_link_panel_color(fdt);
        assert(property(fdt, panel, "xiaomi,ambient-color-input") == input);
    }
    config(fdt, "xiaomi,other-panel", 1);
    uke_hardware_link_panel_color(fdt);
    assert(fdt_path_offset(fdt, reader) == -FDT_ERR_NOTFOUND);
    config(fdt, compatible[0], 0);
    uke_hardware_link_panel_color(fdt);
    assert(fdt_path_offset(fdt, reader) == -FDT_ERR_NOTFOUND);
    puts("Both fitted O82 DT tuples and optional supplier refusal passed.");
}
C
gcc -O2 -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$out/check.c" -lfdt -o "$out/check"
ASAN_OPTIONS=detect_leaks=0 "$out/check"
