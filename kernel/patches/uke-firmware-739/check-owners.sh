#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src="$(realpath "$1")/drivers/iio/common/uke-ssc"
driver="$src/uke-ssc-iio.c"
d=$(mktemp -d)
trap 'rm -f "$d/check.c" "$d/check" "$d/check.o"; rmdir "$d"' EXIT
cd "$d"
{
cat <<'C'
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <sys/types.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef unsigned long long u64;
typedef long long s64;
#include "uke-ssc-protocol.c"
enum iio_chan_type { IIO_ACCEL, IIO_ANGL_VEL, IIO_MAGN, IIO_LIGHT, IIO_PROXIMITY,
 IIO_TEMP, IIO_GRAVITY, IIO_ROT, IIO_COUNT,IIO_STEPS };
C
sed -n '/^#define SSC_SENSOR_COUNT/p;/^#define SSC_FLICKER_CHANNELS/p;/^enum ssc_stream_user {/,/^};/p;/^enum ssc_kind {/,/^};/p;/^static const struct ssc_description ssc_descriptions/,/^};/p' "$driver"
cat <<'C'
static int admin,online,starts,stops,failure,mutex,locked;
#define capable(x) admin
#define ssc_current(x) online
#define mutex_lock(l) assert(!mutex++)
#define mutex_unlock(l) assert(!--mutex)
#define lockdep_assert_held(l) assert(mutex)
#define spin_lock_irqsave(l,f) do { (void)(l);assert(!locked++);(f)=1;}while(0)
#define spin_unlock_irqrestore(l,f) assert(!--locked && (f))
#define sysfs_emit_at(b,n,...) snprintf((b)+(n),4096-(n),__VA_ARGS__)
struct device_attribute;
struct device;
struct ssc_sensor {
 const struct ssc_description *description;
 struct ssc_controller *controller;
 bool buffer_fault,heading_fault,stream_active,ready,need_stop;
 unsigned stream_users;int error;
 u64 ticks,sample_sequence;
 s64 sample[1];
};
struct ssc_controller {
 int control,state;
 struct {int next_axis;} accel_batch;
 struct ssc_sensor sensor[SSC_SENSOR_COUNT];
};
static struct ssc_controller ctx;
static struct ssc_controller *dev_get_drvdata(struct device *dev){return &ctx;}
static int ssc_start(struct ssc_sensor *s) {
 assert(!locked&&mutex);starts++;
 if(failure)return -ETIMEDOUT;
 s->stream_active=true;return 0;
}
static int ssc_stop(struct ssc_sensor *s) {
 assert(!locked&&mutex);stops++;s->stream_active=false;s->ticks=0;return 0;
}
#define ssc_rate(a) 0
C
sed -n '/^static unsigned int ssc_stream_wanted(/,/^struct ssc_sample_identity {/ { /^struct ssc_sample_identity {/!p; }; /^static bool ssc_attributes_usable(/,/^}/p' "$driver"
cat <<'C'
static int set(const char *p){return ssc_features_store(NULL,NULL,p,strlen(p));}
int main(void) {
 char out[4096],on[64],off[64];
 int total=0;
 for(int i=0;i<SSC_SENSOR_COUNT;i++){
  ctx.sensor[i].description=&ssc_descriptions[i];ctx.sensor[i].controller=&ctx;
 }
 assert(set("sar 1\n")==-EPERM);admin=1;
 const char *bad[]={""," 1","sar","sar  1","sar -1","sar 3","sar 1\n\n","sar 0\nsar 1","accel 1","pickup 1","../sar 1","tilt 1 "};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(set(bad[i])==-EINVAL);
 assert(ssc_features_store(NULL,NULL,"sar\0 1",6)==-EINVAL);
 assert(ssc_features_show(NULL,NULL,out)>0&&strstr(out,"sar 0 0 0\n"));
 for(int i=0;i<SSC_SENSOR_COUNT;i++){
  struct ssc_sensor *s=&ctx.sensor[i];
  if(!ssc_feature(s))continue;
  const char *name=s->description->datatype;total++;
  int a=snprintf(on,sizeof(on),"%s 1\n",name),b=snprintf(off,sizeof(off),"%s 0",name);
  starts=stops=0;online=1;assert(set(on)==-ENODEV);s->ready=true;
  s->need_stop=true;assert(set(on)==-ENODEV);s->need_stop=false;
  online=0;assert(set(on)==-ENODEV);online=1;
  failure=1;assert(set(on)==-ETIMEDOUT&&!s->stream_users);failure=0;
  assert(set(on)==a&&set(on)==a&&starts==2&&s->stream_active);
  assert(ssc_feature_samples_show(NULL,NULL,out)==0);
  s->ticks=123;s->sample_sequence=42;s->sample[0]=1;
  assert(ssc_feature_samples_show(NULL,NULL,out)>0&&strstr(out," 42 123 1\n"));
  online=0;assert(ssc_feature_samples_show(NULL,NULL,out)==0);online=1;
  s->error=-EPROTO;assert(ssc_feature_samples_show(NULL,NULL,out)==0);s->error=0;
  s->stream_active=false;
  assert((ssc_feature_samples_show(NULL,NULL,out)>0)==(s->description->kind>=SSC_SIGNIFICANT));
  s->stream_active=true;
  mutex=1;assert(!ssc_stream_get(s,SSC_STREAM_BUFFER));mutex=0;
  assert(set(off)==b&&set(off)==b&&s->stream_active&&starts==2&&!stops);
  assert(ssc_feature_samples_show(NULL,NULL,out)==0);
  mutex=1;assert(!ssc_stream_put(s,SSC_STREAM_BUFFER));mutex=0;
  assert(!s->stream_users&&!s->stream_active&&stops==1);
  struct uke_ssc_attributes attr={.available=true,.physical=true,.stream_type=s->description->kind>=SSC_SIGNIFICANT?2:1};
  if(!strcmp(name,"sar_algo")){assert(!ssc_attributes_usable(s->description,&attr));strcpy(attr.name,"sar_detector");}
  assert(ssc_attributes_usable(s->description,&attr));attr.hlos_incompatible=true;
  assert(!ssc_attributes_usable(s->description,&attr));attr.hlos_incompatible=false;attr.available=false;
  assert(!ssc_attributes_usable(s->description,&attr));
 }
 assert(total==9&&!mutex&&!locked);
 puts("SSC 9 features: authorization, syntax, disconnection, failure rollback, shared stream, stale sample, one-shot and metadata gates OK");
 for(unsigned near=0;near<3;near++)for(unsigned status=0;status<5;status++){
  u8 bytes[]={8,near,18,2,0xaa,0x55,24,status};
  struct uke_ssc_proximity out;
  for(int len=0;len<=sizeof(bytes);len++){
   int ret=uke_ssc_decode_proximity((struct uke_ssc_view){bytes,len},true,&out);
   if(len==sizeof(bytes)&&near<=1&&status<=3)assert(!ret&&out.near==near&&out.status==status&&!out.has_adc);
   else assert(ret<0);
  }
 }
 puts("SAR 135 wire cases including opaque extension, truncated data and range checks OK");
}
C
} > check.c
for cc in gcc clang;do
 "$cc" -I"$src" -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
 gcc -fsanitize=undefined check.o -o check
 ./check
done
