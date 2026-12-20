#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(realpath "$1")
iris=$src/drivers/media/platform/qcom/iris
wifi=$src/drivers/net/wireless/ath/ath11k
cpu=$src/drivers/firmware/arm_scmi/uke-cpucp-observe.c
amp=$src/sound/soc/codecs/fs19xx.c
d=$(mktemp -d)
trap 'rm -f "$d/check.c" "$d/check" "$d/check.o"; rmdir "$d"' EXIT
cd "$d"
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define dev_get_drvdata(dev) ((dev)->data)
#define sysfs_emit(b,...) snprintf(b,4096,__VA_ARGS__)
#define sysfs_emit_at(b,n,...) snprintf(b+n,4096-n,__VA_ARGS__)
struct device {void *data;};
struct device_attribute;
static struct device dev;
static char out[4096];
static void reset(void) {memset(out,0,sizeof(out));}
typedef unsigned int u32, __le32;
typedef unsigned long long u64;
struct scmi_protocol_handle {int unused;};
#define le32_to_cpu(x) (x)
#define check_add_overflow __builtin_add_overflow
static u32 version=0x10000;
static const struct { unsigned supported_version; } uke_memlat_protocol = { 0x10000 };
static int uke_cpucp_version_get(void *d, u32 *v){*v=version;return 0;}
static int nodes=3;
static int uke_dcvs_present(const char *s){ return nodes & (!strcmp(s,"qcom,dynpf") ? 2 : 1); }
static u64 ktime_get_boottime_ns(void){ static u64 t; return ++t; }
C
sed -n '/^#define UKE_C1DCVS_ALGO/,/^};/p' "$cpu"
cat <<'C'
static struct uke_perfstat_attributes table;
static int fail,step;
static unsigned val[3]={1,7,1};
static int uke_cpucp_get(const void *ph, u64 tag,u32 id,const void *in,size_t len,void *dst,size_t n)
{
 assert(!in&&!len);
 if (tag==UKE_PERFSTAT_ALGO) {
  assert(id==2&&n==sizeof(table)); memcpy(dst,&table,n); return 0;
 }
 assert(step<3&&id==1&&n==4);
 assert(tag==(step==1?UKE_DYNPF_ALGO:UKE_C1DCVS_ALGO));
 memcpy(dst,&val[step],4); return ++step==fail?-ETIMEDOUT:0;
}
C
sed -n '/^static int uke_c1dcvs_get_enable(/,/^}/p; /^static int uke_perfstat_get_size(/,/^}/p; /^static ssize_t \(dcvs_window\|protocol_version\|perfstat_bytes\)_show(/,/^}/p' "$cpu"
cat <<'C'
static void cpucp(void) {
 assert(protocol_version_show(&dev,NULL,out)==4&&!strcmp(out,"1.0\n"));
 version++;reset();assert(protocol_version_show(&dev,NULL,out)==-EPROTONOSUPPORT && !*out);
 for(nodes=0;nodes<3;nodes++) assert(dcvs_window_show(&dev,NULL,out)==-ENODEV && !step);
 for(fail=1;fail<=3;fail++) {
  step=0;assert(dcvs_window_show(&dev,NULL,out)==-ETIMEDOUT&&step==fail&&!*out);
 }
 fail=0;step=0;val[2]=0;assert(dcvs_window_show(&dev,NULL,out)==-EAGAIN&&!*out);
 step=0;val[2]=2;assert(dcvs_window_show(&dev,NULL,out)==-EPROTO&&!*out);
 step=0;val[2]=1;assert(dcvs_window_show(&dev,NULL,out)>0&&strstr(out," c1dcvs=1 dynpf_raw=7\n"));
 table.address_low=4;
 for(unsigned i=0;i<=65540;i++){
  table.table_size=i;reset();int ret=perfstat_bytes_show(&dev,NULL,out);
  if(i<20 || i>65536 || i%4) assert(ret==-EPROTO&&!*out);
  else assert(ret>0);
 }
 table.table_size=24;
 table.address_low=0;assert(perfstat_bytes_show(&dev,NULL,out)==-EPROTO);
 table.address_low=3;assert(perfstat_bytes_show(&dev,NULL,out)==-EPROTO);
 table.address_high=0xffffffff;table.address_low=0xfffffff0;
 assert(perfstat_bytes_show(&dev,NULL,out)==-EPROTO);
 puts("CPUCP version, missing nodes, interruptions, transitions, 65541 lengths, address bounds OK");
}
C
sed -n '/^enum iris_uke_counter {/,/^};/p' "$iris/iris_core.h"
grep -E '^#define HFI_.*[[:space:]]0x[0-9A-Fa-f]+$' "$iris/iris_hfi_gen2_defines.h"
cat <<'C'
static int sm7675_data;
#define ENCODER 1
#define atomic64_inc(x) (++*(x))
#define atomic64_read(x) (*(x))
struct iris_core {int *iris_platform_data; long long uke_hfi[2][UKE_HFI_COUNTERS];};
struct iris_inst {struct iris_core *core;int domain;};
struct iris_hfi_packet {u32 type;};
C
sed -n '/^static void iris_uke_record_reply(/,/^}/p' "$iris/iris_hfi_gen2_response.c"
sed -n '/^static ssize_t uke_hfi_replies_show(/,/^}/p' "$iris/iris_probe.c"
cat <<'C'
static void video(void) {
 unsigned ids[]={
C
sed -n '/^enum iris_uke_counter {/,/^};/s/^[[:space:]]*UKE_\(HFI_\(CMD\|PROP\)_.*\),/\1,/p' "$iris/iris_core.h"
cat <<'C'
 HFI_PROP_END-1,HFI_CMD_END-1,HFI_INFORMATION_BEGIN+1,0x05000001};
 struct iris_core core={0};struct iris_inst inst={&core,0};dev.data=&core;
 assert(ARRAY_SIZE(ids)==31&&UKE_HFI_COUNTERS==31);
 struct iris_hfi_packet pkt={ids[0]};iris_uke_record_reply(&inst,&pkt);
 assert(uke_hfi_replies_show(&dev,NULL,out)==-ENODEV);
 core.iris_platform_data=&sm7675_data;
 for(int dir=0;dir<2;dir++) for(int i=0;i<31;i++){
  pkt.type=ids[i];inst.domain=dir;
  assert(!core.uke_hfi[dir][i]);iris_uke_record_reply(&inst,&pkt);
  assert(core.uke_hfi[dir][i]==1);
 }
 assert(uke_hfi_replies_show(&dev,NULL,out)>0);
 char *s=strtok(out,"\n");assert(s&&!strcmp(s,"reply decoder encoder"));
 for(int i=0;i<31;i++){s=strtok(NULL,"\n");assert(s&&strstr(s," 1 1")&&!strstr(s,"(null)"));}
 assert(!strtok(NULL,"\n"));puts("Iris 31 reply families x decoder/encoder and platform guard OK");
}
enum {
C
grep -E '^[[:space:]]+WMI_TLV_SERVICE_[A-Za-z0-9_]+ = [0-9]+,' "$wifi/wmi.h"
cat <<'C'
 ATH11K_HW_WCN6750_HW10=1, ATH11K_FLAG_REGISTERED=0, ATH11K_FLAG_UNREGISTERING, ATH11K_FLAG_CRASH_FLUSH, ATH11K_FLAG_RECOVERY
};
static int compatible;
#define of_machine_is_compatible(s) compatible
#define test_bit(i,v) ((unsigned)(((v)[(i)/64]>>((i)%64))&1))
struct ath11k_base {int hw_rev;unsigned long dev_flags;struct {unsigned long svc_map[8];} wmi_ab;};
C
sed -n '/^static ssize_t uke_wmi_services_show(/,/^}/p' "$wifi/ahb.c"
cat <<'C'
static void wireless(void){
 struct ath11k_base ab={0};dev.data=&ab;
 assert(uke_wmi_services_show(&dev,NULL,out)==-ENODEV);
 ab.hw_rev=1;assert(uke_wmi_services_show(&dev,NULL,out)==-ENODEV);
 compatible=1;
 for(int f=0;f<16;f++){
  ab.dev_flags=f; if(f!=1)assert(uke_wmi_services_show(&dev,NULL,out)==-EAGAIN);
 }
 ab.dev_flags=1;
 int distinct=0;
 for(unsigned bit=0;bit<512;bit++){
  unsigned lines=0,hits=0;
  ab.wmi_ab.svc_map[bit/64]=1ul<<(bit%64);
  assert(uke_wmi_services_show(&dev,NULL,out)>0);
  for(char *s=strtok(out,"\n");s;s=strtok(NULL,"\n")) {
   unsigned id,val; assert(sscanf(s,"%*s %u %u",&id,&val)==2&&id<512&&val==(bit==id));lines++;hits+=val;
  }
  assert(lines==23&&hits<=1);distinct+=hits;
  ab.wmi_ab.svc_map[bit/64]=0;
 }
 assert(distinct==23);puts("ath11k 512 one-hot service maps, 23 distinct IDs and 15 unavailable states OK");
}
struct fs19xx_priv {int volume_limit,require_protection,stream_active,powered,unmuted,draining,suspended,removing,lock;};
struct snd_soc_component {struct fs19xx_priv *fs;};
struct snd_kcontrol {struct snd_soc_component *chip;};
struct snd_ctl_elem_value {struct {struct {long value[4];} integer;} value;};
#define guard(x) (void)
#define snd_kcontrol_chip(k) ((k)->chip)
#define snd_soc_component_get_drvdata(c) ((c)->fs)
static int configured,running;
#define q6apm_fs19xx_configured() configured
#define q6apm_fs19xx_running() running
C
grep '^#define FS19XX_VOL_UKE_OEM' "$amp"
sed -n '/^static int fs19xx_gain_status_get(/,/^}/p' "$amp"
cat <<'C'
static void audio(void){
 struct fs19xx_priv x={0};struct snd_soc_component comp={&x};struct snd_kcontrol k={&comp};
 struct snd_ctl_elem_value state;
 for(int i=0;i<1024;i++) {
  x.volume_limit=(i&1)?243:223;x.require_protection=i&2;configured=i&4;running=i&8;
  x.stream_active=i&16;x.powered=i&32;x.unmuted=i&64;x.draining=i&128;
  x.suspended=i&256;x.removing=i&512;
  assert(!fs19xx_gain_status_get(&k,&state));
  long *v=state.value.integer.value;
  assert(v[0]==(i&1)&&v[1]==((i&6)==6)&&v[2]==((i&14)==14)&&v[3]==((i&1022)==126));
  assert(x.volume_limit==((i&1)?243:223));
 }
 puts("FS19xx 1024 synthetic status combinations, no gain write OK");
}
int main(void){cpucp();video();wireless();audio();}
C
} > check.c
for cc in gcc clang; do
 "$cc" -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
 gcc -fsanitize=undefined check.o -o check
 ./check
done
