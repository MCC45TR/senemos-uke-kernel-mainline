// SPDX-License-Identifier: GPL-2.0-only
// PC adapter for the prepared Senemos ABL implementation. No device I/O.
#define _GNU_SOURCE
#include <errno.h>
#include <libfdt.h>
#include <linux/kconfig.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "setup.h"

#define __KERNEL__
#define __init
#define __initdata
#define __initconst
#define __aligned(x) __attribute__((aligned(x)))
#define __ro_after_init
#define __pa_symbol(x) ((uintptr_t)(x))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ELFNOTE64(...)
#define pr_info(...)
#define pr_notice(...)
#define pr_warn(...)
#define pr_crit(...)
#define cpu_relax() exit(2)
typedef uintptr_t phys_addr_t;
typedef uint32_t u32;
#include "uke-abl.c"
#undef __KERNEL__

static unsigned char input[UKE_FDT_CAPACITY] __aligned(8);
static unsigned char original[UKE_FDT_CAPACITY] __aligned(8);
static unsigned char overlay[UKE_FDT_CAPACITY] __aligned(8);

static void check(int ok, const char *stage)
{
    if (!ok) {
        fprintf(stderr, "Uke ABL replay failed at %s\n", stage);
        exit(1);
    }
}

static void tree(const char *name, void *data)
{
    FILE *f = fopen(name, "rb");
    check(f != NULL, "open tree");
    size_t n = fread(data, 1, UKE_FDT_CAPACITY, f);
    check(feof(f) && !ferror(f) && n >= sizeof(struct fdt_header) &&
          !fdt_check_full(data, n) && fdt_totalsize(data) == n, "tree structure");
    fclose(f);
}

// These are compiled into the Image. Reject a preparation with unrelated
// board overlays before using any of its selector results.
static void match_overlays(void)
{
    FILE *f = fopen("boot/kernel", "rb");
    struct stat st;
    check(f && !fstat(fileno(f), &st) && st.st_size > 0 && st.st_size <= 96 * 1024 * 1024,
          "kernel size");
    void *image = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fileno(f), 0);
    check(image != MAP_FAILED, "map kernel");
    check(memmem(image, st.st_size, uke_ufs_overlay, sizeof(uke_ufs_overlay)) &&
          memmem(image, st.st_size, uke_usb_overlay, sizeof(uke_usb_overlay)) &&
          memmem(image, st.st_size, uke_lights_overlay, sizeof(uke_lights_overlay)),
          "embedded overlays");
    munmap(image, st.st_size);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *const board[] = {
        "model", "compatible", "qcom,board-id", "qcom,msm-id",
        "qcom,pmic-id", "qcom,pmic-id-size", "xiaomi,miboard-id",
    };
    char line[1024], panel[128], splash[33], chosen[COMMAND_LINE_SIZE];
    unsigned char reg[16];
    unsigned int soc;
    int end, bytes;
    phys_addr_t physical = 0;
    check(argc == 3 && strlen(argv[1]) < COMMAND_LINE_SIZE, "arguments");
    match_overlays();
    tree("base.dtb", original);
    tree("board.dtbo", overlay);
    // The reviewed private capture supplies only boot-time measurements.
    // Keep these values out of command lines, output and child processes.
    check(fgets(line, sizeof(line), stdin) &&
          sscanf(line, "uke-abl-v1 %*95s %*16[0-9a-f] %u %127s %32[0-9a-f]%n",
                 &soc, panel, splash, &end) == 3 &&
          strlen(splash) == 32 && !strcmp(line + end, "\n"), "capture");
    const fdt32_t *id = fdt_getprop(original, 0, "qcom,msm-id", &bytes);
    check(id && bytes == 8 && fdt32_to_cpu(*id) == soc, "SoC");
    for (int i = 0; i < 16; i++)
        check(sscanf(splash + i * 2, "%2hhx", reg + i) == 1, "splash");

    check(!fdt_open_into(original, input, sizeof(input)), "expand");
    for (size_t i = 0; i < ARRAY_SIZE(board); ++i) {
        const void *value = fdt_getprop(overlay, 0, board[i], &bytes);
        check(value && bytes > 0 && !fdt_setprop(input, 0, board[i], value, bytes),
              "board properties");
    }
    check(!fdt_overlay_apply(input, overlay), "stock overlay");
    int n = snprintf(chosen, sizeof(chosen), "%s %s", panel, argv[2]);
    int node = fdt_path_offset(input, "/chosen");
    check(n > 0 && (size_t)n < sizeof(chosen) && node >= 0 &&
          !fdt_setprop_string(input, node, "bootargs", chosen), "chosen");
    node = fdt_path_offset(input, "/reserved-memory/splash_region");
    check(node >= 0 && !fdt_setprop(input, node, "reg", reg, sizeof(reg)) &&
          !fdt_pack(input), "splash region");

    char cmdline[COMMAND_LINE_SIZE];
    strcpy(cmdline, argv[1]);
    uke_abl_prepare_cmdline(input, cmdline, sizeof(cmdline));
    check(!strcmp(cmdline, argv[1]), "untransformed tree changed command line");
    size_t size = fdt_totalsize(input);
    memcpy(original, input, size);
    void *selected = uke_abl_prepare_fdt(input, size, &physical);
    check(selected == uke_fdt && physical == (uintptr_t)selected &&
          !memcmp(input, original, size) && !fdt_check_full(selected, fdt_totalsize(selected)),
          "board admission");
    uke_abl_prepare_cmdline(selected, cmdline, sizeof(cmdline));
    // Compare privately with the independently invoked selector. No
    // generated command line or transformed tree leaves this process.
    FILE *expected = fopen("cmdline", "rb");
    size_t len = strnlen(cmdline, sizeof(cmdline));
    check(expected && len < sizeof(cmdline) && fread(chosen, 1, len, expected) == len &&
          !memcmp(chosen, cmdline, len) && fgetc(expected) == '\n' &&
          fgetc(expected) == EOF && !ferror(expected), "selector agreement");
    fclose(expected);
    return 0;
}
