#!/usr/bin/bash
set -Eeuo pipefail
panel=${1:?kernel source}/drivers/gpu/drm/panel/panel-xiaomi-o82-factory-icc.h
out=${2:?fixture directory}
mkdir -p "$out"
cat > "$out/dual.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define READ_ONCE(v) (v)
#define HZ 100
#define time_before(a, b) ((long)((a) - (b)) < 0)
#define dev_warn_ratelimited(dev, ...) ((void)(dev))
static unsigned long jiffies;
struct device { int unused; };
struct firmware { const unsigned char *data; size_t size; };
struct o82_factory_icc { const struct firmware *firmware; unsigned long retry; int error; };
enum o82_factory_icc_kind { O82_FACTORY_ICC_SRGB_D65, O82_FACTORY_ICC_P3_D65, O82_FACTORY_ICC_COUNT };
struct o82_panel { const int *profiles; int removing; struct o82_factory_icc factory_icc[O82_FACTORY_ICC_COUNT]; };
static int o82_36_02_0a_profiles[1], o82_42_02_0b_profiles[1];
static unsigned requests, releases;
static const char *expected_name;
static int result;
static const unsigned char valid[] = {1}, malformed[] = {0};
static const struct firmware good = {valid, 1}, bad = {malformed, 1};
static bool o82_factory_icc_valid(const unsigned char *data, size_t size) { return size == 1 && data[0] == 1; }
static void release_firmware(const struct firmware *fw) { assert(fw == &bad); releases++; }
static int request_firmware_direct(const struct firmware **fw, const char *name, struct device *dev)
{
    (void)dev;
    assert(strcmp(name, expected_name) == 0);
    requests++;
    if (result < 0)
        return result;
    *fw = result == 0 ? &good : &bad;
    return 0;
}
C
awk '/^static const struct \{/ { extract=1 } /^static ssize_t o82_factory_color_profile_show/ { exit !extract } extract { print }' "$panel" >> "$out/dual.c"
cat >> "$out/dual.c" <<'C'
int main(void)
{
    const int *variants[] = {o82_36_02_0a_profiles, o82_42_02_0b_profiles};
    const char *srgb[] = {"qcom/sm7675/uke/o82-36-02-0a-factory-srgb-d65.icc", "qcom/sm7675/uke/o82-42-02-0b-factory-srgb-d65.icc"};
    const char *p3[] = {"qcom/sm7675/uke/o82-36-02-0a-factory-p3-d65.icc", "qcom/sm7675/uke/o82-42-02-0b-factory-p3-d65.icc"};
    struct device dev = {0};
    assert(strcmp(o82_factory_profiles[O82_FACTORY_ICC_SRGB_D65].label, "O82 Factory sRGB D65") == 0);
    assert(strcmp(o82_factory_profiles[O82_FACTORY_ICC_P3_D65].label, "O82 Factory Display P3 D65") == 0);
    for (unsigned i = 0; i < 2; i++) {
        struct o82_panel panel = {.profiles = variants[i]};
        unsigned before = requests, before_release = releases;
        expected_name = p3[i]; result = -ENOENT;
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_P3_D65) == -ENOENT);
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_P3_D65) == -ENOENT);
        assert(requests == before + 1);
        expected_name = srgb[i]; result = 0;
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_SRGB_D65) == 0);
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_SRGB_D65) == 0);
        assert(requests == before + 2);
        expected_name = p3[i]; result = 1; jiffies += 30 * HZ;
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_P3_D65) == -EINVAL);
        assert(releases == before_release + 1);
        result = 0; jiffies += 30 * HZ;
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_P3_D65) == 0);
        assert(panel.factory_icc[0].firmware && panel.factory_icc[1].firmware);
        assert(requests == before + 4);
        panel.removing = 1;
        assert(o82_factory_icc_get(&dev, &panel, O82_FACTORY_ICC_SRGB_D65) == -ENODEV);
    }
    struct o82_panel unknown = {0};
    assert(o82_factory_icc_get(&dev, &unknown, O82_FACTORY_ICC_P3_D65) == -ENODEV);
    puts("O82 dual ICC fitted routing, independent retry, malformed refusal and teardown passed.");
    return 0;
}
C
for cc in gcc clang; do
    "$cc" -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined -fno-omit-frame-pointer "$out/dual.c" -o "$out/dual-$cc"
    ASAN_OPTIONS=detect_leaks=0 "$out/dual-$cc"
done
