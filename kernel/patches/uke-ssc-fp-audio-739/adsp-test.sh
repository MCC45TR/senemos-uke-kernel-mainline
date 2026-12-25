#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the production transform with the in-tree libfdt and exercise the
# Uke allocation and refusal paths without a DSP or any SCM transaction.
set -euo pipefail
src=$(realpath "$1")
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
cd "$d"
fd=$src/scripts/dtc/libfdt
{
cat <<'C'
#include <assert.h>
#include <libfdt.h>
#include <stdio.h>
#include <string.h>
#define UKE_INIT
C
sed -n '/^static int UKE_INIT uke_audio_cells(/,/^static int UKE_INIT uke_backlight_bus(/p' "$src/arch/arm64/kernel/uke-abl.c" | sed '$d'
cat <<'C'
#define node(p) fdt_path_offset(tree,p)
#define set(p,n,v) assert(!fdt_setprop_u32(tree,node(p),n,v))
#define tag(p,n) assert(!fdt_setprop(tree,node(p),n,NULL,0))
#define str(p,n,v) assert(!fdt_setprop_string(tree,node(p),n,v))
#define prop(p,n) fdt_getprop(tree,node(p),n,NULL)
static unsigned char tree[8192] __attribute__((aligned(8)));
static const char *pool="/reserved-memory/adsp_heap_region";
static const char *owner="/soc/qcom,msm-adsprpc-mem";
static const char *provider="/soc/qcom,msm_fastrpc";
static const char *channel="/soc/channel";
static void create(void)
{
    fdt32_t limits[4] = {0,0,0,cpu_to_fdt32(0xffffffff)};
    fdt32_t vm[2] = {cpu_to_fdt32(22),cpu_to_fdt32(37)};
    memset(tree,0,sizeof(tree));
    assert(!fdt_create_empty_tree(tree,sizeof(tree)));
    assert(fdt_add_subnode(tree,0,"soc")>0);
    assert(fdt_add_subnode(tree,0,"reserved-memory")>0);
    assert(fdt_add_subnode(tree,node("/reserved-memory"),"adsp_heap_region")>0);
    assert(fdt_add_subnode(tree,node("/soc"),"channel")>0);
    assert(fdt_add_subnode(tree,node("/soc"),"qcom,msm_fastrpc")>0);
    assert(fdt_add_subnode(tree,node("/soc"),"qcom,msm-adsprpc-mem")>0);
    str(channel,"compatible","qcom,fastrpc");
    str(owner,"compatible","qcom,msm-adsprpc-mem-region");
    str(provider,"compatible","qcom,msm-fastrpc-compute");
    str(pool,"compatible","shared-dma-pool");
    tag(pool,"reusable"); tag(owner,"restrict-access"); tag(provider,"qcom,fastrpc-adsp-audio-pdr");
    set(pool,"phandle",197);set(owner,"memory-region",197);
    assert(!fdt_setprop_u64(tree,node(pool),"size",0xc00000));
    assert(!fdt_setprop_u64(tree,node(pool),"alignment",0x400000));
    assert(!fdt_setprop(tree,node(pool),"alloc-ranges",limits,sizeof(limits)));
    assert(!fdt_setprop(tree,node(provider),"qcom,adsp-remoteheap-vmid",vm,sizeof(vm)));
}
static void banks(void)
{
    static const char *const cb[] = {"qcom,msm_fastrpc_compute_cb10",
        "qcom,msm_fastrpc_compute_cb11", "qcom,msm_fastrpc_compute_cb12"};
    const unsigned int pd[] = {1,3,2};
    const char *path = "/soc/remoteproc-adsp@03000000/glink-edge/qcom,msm_fastrpc_rpmsg";
    const char *sensor = "/soc/qcom,msm_fastrpc/qcom,msm_fastrpc_compute_cb11";
    const char *smmu = "/soc/apps-smmu@15000000";
    char s[128];
    for (int pass=0;pass<14;pass++) {
        create();
        assert(fdt_add_subnode(tree,node("/soc"),"apps-smmu@15000000")>0);
        set(smmu,"phandle",297);
        assert(fdt_add_subnode(tree,node("/soc"),"remoteproc-adsp@03000000")>0);
        assert(fdt_add_subnode(tree,node("/soc/remoteproc-adsp@03000000"),"glink-edge")>0);
        assert(fdt_add_subnode(tree,node("/soc/remoteproc-adsp@03000000/glink-edge"),"qcom,msm_fastrpc_rpmsg")>0);
        str(path,"compatible","qcom,msm-fastrpc-rpmsg");
        str(path,"qcom,glink-channels","fastrpcglink-apps-dsp");
        for(int i=0;i<3;i++) {
            fdt32_t map[]={cpu_to_fdt32(297),cpu_to_fdt32(0x1003+i),cpu_to_fdt32(0x80),
                           cpu_to_fdt32(297),cpu_to_fdt32(0x1043+i),cpu_to_fdt32(0x20)};
            assert(fdt_add_subnode(tree,node(provider),cb[i])>0);
            snprintf(s,sizeof(s),"%s/%s",provider,cb[i]);
            str(s,"compatible","qcom,msm-fastrpc-compute-cb");
            str(s,"label","adsprpc-smd"); str(s,"status","disabled");
            tag(s,"dma-coherent");set(s,"pd-type",pd[i]);
            assert(!fdt_setprop(tree,node(s),"iommus",map,sizeof(map)));
        }
        set(sensor,"shared-cb",8);
        assert(!fdt_setprop_u64(tree,node(sensor),"qcom,iommu-dma-addr-pool",0x10000000f0000000ULL));
        switch(pass) {
        case 1: set(sensor,"pd-type",2);break;
        case 2: set(sensor,"shared-cb",7);break;
        case 3: tag(sensor,"qcom,secure-context-bank");break;
        case 4: set(sensor,"iommus",1);break;
        case 5: str(sensor,"label","cdsprpc-smd");break;
        case 6: assert(!fdt_delprop(tree,node(sensor),"dma-coherent"));break;
        case 7: set(sensor,"qcom,iommu-dma-addr-pool",1);break;
        case 8: assert(!fdt_del_node(tree,node(sensor)));break;
        case 9: str(sensor,"status","okay");break;
        case 10: assert(!fdt_delprop(tree,node(sensor),"status"));break;
        case 11: tag(pool,"linux,cma-default");break;
        case 12: set(provider,"qcom,adsp-remoteheap-vmid",22);break;
        case 13: set(sensor,"pd-type",2);tag(pool,"linux,cma-default");break;
        }
        assert(!uke_sensor_fastrpc(tree));
        assert(!fdt_check_full(tree,sizeof(tree)));
        assert(!!prop(path,"memory-region") == (pass < 11));
        assert(!!prop(path,"qcom,vmids") == (pass < 11));
        assert(!!prop(owner,"memory-region") == (pass >= 11));
        assert(!!prop(pool,"no-map") == (pass < 11));
        int child=fdt_first_subnode(tree,node(path));
        for (unsigned int i=3;i<=5;i++) {
            if (i==4 && pass) continue;
            unsigned int expected[]={297,0x1000+i,0x80,297,0x1040+i,0x20};
            assert(child>=0 && uke_audio_cells(tree,child,"reg",&i,1));
            assert(uke_audio_cells(tree,child,"iommus",expected,6));
            assert(!fdt_getprop(tree,child,"qcom,nsessions",NULL));
            child=fdt_next_subnode(tree,child);
        }
        assert(child==-FDT_ERR_NOTFOUND);
    }
    puts("Uke FastRPC: root 3, sensors 4, audio 5, 13 fallback cases passed");
}
int main(void)
{
    const unsigned int heap[] = {197}, vmids[] = {22,37};
    unsigned char saved[sizeof(tree)];
    banks();
    create();
    assert(uke_audio_pd_heap(tree,channel)==1);
    assert(!fdt_check_full(tree,sizeof(tree)));
    assert(!prop(pool,"reusable") && !prop(pool,"compatible") && prop(pool,"no-map"));
    assert(!prop(owner,"memory-region") && !strcmp(prop(owner,"status"),"disabled"));
    assert(uke_audio_cells(tree,node(channel),"memory-region",heap,1));
    assert(uke_audio_cells(tree,node(channel),"qcom,vmids",vmids,2));
    for (int i=0;i<17;++i) {
        if(i) create();
        switch(i) {
        case 0:break; /* idempotence */
        case 1:set(pool,"phandle",199);break;
        case 2:set(channel,"memory-region",1);break;
        case 3:set(provider,"qcom,adsp-remoteheap-vmid",22);break;
        case 4:set(provider,"memory-region",197);break;
        case 5:set(pool,"alignment",2);break;
        case 6:tag(pool,"reg");break;
        case 7:str(pool,"status","disabled");break;
        case 8:tag(pool,"linux,cma-default");break;
        case 9:set(pool,"size",1);break;
        case 10:tag(channel,"qcom,vmids");break;
        case 11:set(pool,"alloc-ranges",0);break;
        case 12:assert(!fdt_delprop(tree,node(owner),"restrict-access"));break;
        case 13:assert(!fdt_delprop(tree,node(provider),"qcom,fastrpc-adsp-audio-pdr"));break;
        case 14:str(pool,"compatible","unknown");break;
        case 15:tag(pool,"no-map");break;
        case 16:assert(!fdt_setprop_u64(tree,node(provider),"qcom,adsp-remoteheap-vmid",0x1600000024ULL));break;
        }
        memcpy(saved,tree,sizeof(tree));
        assert(!uke_audio_pd_heap(tree,channel));
        assert(!memcmp(saved,tree,sizeof(tree)));
    }
    puts("Uke Audio PD: no-map ownership, repeat and 16 refused changes passed");
}
C
} >check.c
gcc -O2 -I"$fd" -c "$fd"/{fdt,fdt_ro,fdt_rw,fdt_wip,fdt_sw,fdt_empty_tree,fdt_strerror,fdt_check}.c
for cc in gcc clang; do
    "$cc" -O2 -Wall -Wextra -Werror -I"$fd" -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o probe.obj
    gcc -fsanitize=undefined probe.obj ./*.o -o check
    ./check
done
