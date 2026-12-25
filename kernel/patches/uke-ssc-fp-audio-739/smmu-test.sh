#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the real fitted SMMU decision, with no register access.
set -euo pipefail
f=$(realpath -e "$1/drivers/iommu/arm/arm-smmu/arm-smmu-qcom.c")
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
cd "$d"
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
typedef uint32_t u32;
typedef u32 __be32;
struct device_node { const char *compatible; };
struct iommu_fwspec { int num_ids; u32 ids[2]; };
struct device { struct device_node *of_node; struct iommu_fwspec *spec; };
struct arm_smmu_domain { int unused; };
struct arm_smmu_device { struct device *dev; int context_map, num_context_banks; };
static struct device_node cb = { "qcom,fastrpc-compute-cb" };
static struct device_node host = { "qcom,sm7675-boot-smmu" };
static struct iommu_fwspec spec;
static struct device client = { &cb, &spec }, provider = { &host, NULL };
static struct arm_smmu_device smmu = { &provider, 0, 71 };
static char path[128];
static u32 reg, override[3];
static bool coherent, shared, secure;
static unsigned int calls;
static struct device_node *of_find_node_by_path(const char *p)
{
    return !strcmp(path,p) ? &cb : NULL;
}
static bool of_device_is_compatible(struct device_node *n, const char *s)
{
    return n && !strcmp(n->compatible, s);
}
static inline int of_property_read_u32(struct device_node *n, const char *s, u32 *v)
{
    assert(n == &cb && !strcmp(s,"reg"));
    *v = reg;
    return 0;
}
static inline bool of_property_read_bool(struct device_node *n, const char *s)
{
    assert(n == &cb);
    if (!strcmp(s,"dma-coherent")) return coherent;
    if (!strcmp(s,"qcom,nsessions")) return shared;
    assert(!strcmp(s,"qcom,secure-context-bank"));
    return secure;
}
static const u32 *of_get_property(struct device_node *n, const char *s, int *len)
{
    assert(n == &host && !strcmp(s,"qcom,actlr"));
    *len = sizeof(override);
    return override;
}
#define dev_iommu_fwspec_get(d) ((d)->spec)
#define of_node_put(n) ((void)(n))
#define FIELD_GET(mask,v) ((v) & (mask))
#define ARM_SMMU_SMR_ID 0xffffU
#define be32_to_cpu(x) (x)
#define dev_err_probe(d,e,s) (e)
#define __arm_smmu_alloc_bitmap(map,start,end) (++calls, (start))
#define qcom_uke_camss_device(d) false
#define qcom_uke_camss_actlr_matches(s,d) false
#define qcom_uke_eva_device(d) false
#define qcom_uke_eva_actlr_matches(s,d) false
#define qcom_uke_cdsp_domain(s,d) false
#define qcom_uke_cdsp_actlr_matches(s,d) false
#define qcom_uke_video_domain(s,d) false
#define qcom_uke_video_actlr_matches(s) false
#define qcom_uke_display_domain(s,d) false
#define qcom_uke_display_actlr_matches(s) false
#define qcom_uke_hdmi_dma(d) false
#define qcom_uke_audio_config_dma(d,s) false
C
sed -n '/^static bool qcom_uke_sensor_cb(/,/^}$/p; /^static int qcom_uke_smmu_alloc_context_bank(/,/^}$/p' "$f"
cat <<'C'
static void fit(unsigned int i)
{
    snprintf(path,sizeof(path),"/soc/remoteproc-adsp@03000000/glink-edge/qcom,msm_fastrpc_rpmsg/compute-cb@%u",i);
    spec = (struct iommu_fwspec){ 2, { 0x801000+i, 0x201040+i } };
    reg = i;
    coherent = true;
    secure = shared = false;
    override[0] = 0;
}
static void check(int expected)
{
    calls = 0;
    int ret = qcom_uke_smmu_alloc_context_bank(NULL,&smmu,&client,7);
    if (ret != expected) fprintf(stderr,"CB%u returned %d, expected %d\n",reg,ret,expected);
    assert(ret == expected && calls == (expected == 7));
}
int main(void)
{
    fit(3); check(7);
    fit(5); check(7);
    fit(4); check(7);
    for (unsigned int i = 0; i < 2; ++i) {
        for (unsigned int bit = 0; bit < 32; ++bit) {
            fit(4); spec.ids[i] ^= 1U << bit; check(-EOPNOTSUPP);
        }
        fit(4); override[0] = spec.ids[i] & 0xffff; check(-EOPNOTSUPP);
    }
    fit(4); spec.num_ids = 1; check(-EOPNOTSUPP);
    fit(4); spec.num_ids = 0; check(-EINVAL);
    fit(4); reg = 5; check(-EOPNOTSUPP);
    fit(4); path[1] = 'x'; check(-EOPNOTSUPP);
    fit(4); coherent = false; check(-EOPNOTSUPP);
    fit(4); secure = true; check(-EOPNOTSUPP);
    fit(4); shared = true; check(-EOPNOTSUPP);
    fit(4); cb.compatible = "other"; check(-EOPNOTSUPP);
    cb.compatible = "qcom,fastrpc-compute-cb";
    fit(4); host.compatible = "qcom,sm7675-usb-smmu"; check(-EOPNOTSUPP);
    puts("Uke SMMU FastRPC 3/4/5 admitted, 75 invalid clients refused");
}
C
} >test.c
for cc in gcc clang; do
    "$cc" -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c test.c -o test.o
    gcc -fsanitize=undefined test.o -o test
    ./test
done
