// SPDX-License-Identifier: GPL-2.0-only
#include <linux/bootconfig.h>
#include <assert.h>
#define __initconst
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*a))
#define memblock_alloc(s, a) malloc(s)
static int machine = 3;
static int of_machine_is_compatible(const char *s) {
 return (!strcmp(s,"xiaomi,uke") && (machine&1)) || (!strcmp(s,"qcom,sm7675") && (machine&2));
}
#define pr_info(...) do { if (0) printf(__VA_ARGS__); } while(0)
#include "align.h"
static const char prefix[]="androidboot.hardware.sku=ukepgl\nandroidboot.keymaster=1\n";
static const char trailer[]="androidboot.vbmeta.device=PARTUUID=00\n";
static void parse(const char *s,size_t n,bool pass) {
 const char *msg=NULL;
 int pos,ret=xbc_init(s,n,&msg,&pos);
 if (pass) {
  if(ret<=0)fprintf(stderr,"fail %s %d of %zu\n",msg,pos,n);
  assert(ret>0);
  const char *sku=xbc_find_value("androidboot.hardware.sku",NULL);
  assert(sku && !strcmp(sku,"ukepgl"));
  assert(!xbc_find_value("kernel.init",NULL));
  assert(!xbc_find_value("init.args",NULL));
  assert(xbc_find_value("androidboot.vbmeta.device",NULL));
  xbc_exit();
 } else assert(ret<0);
}
static void check(const char *tail,size_t padding,int want) {
 char b[1200],orig[1200];size_t n=strlen(prefix);
 memcpy(b,prefix,n);memset(b+n,0,padding);n+=padding;
 memcpy(b+n,tail,strlen(tail));n+=strlen(tail);
 memcpy(orig,b,n);
 char *out=uke_bootconfig_copy(b,n);
 assert(!memcmp(orig,b,n));
 assert(!!out==want);
 if(padding && *tail) parse(b,n,false);
 if(out){parse(out,n,true);free(out);}
}
/* Synthetic values only. The material following the gap is 370 bytes. */
static const char avb[] =
 "androidboot.vbmeta.device=PARTUUID=00000000-0000-0000-0000-000000000000\n"
 "androidboot.vbmeta.avb_version=1.0\n"
 "androidboot.vbmeta.device_state=unlocked\n"
 "androidboot.vbmeta.hash_alg=sha256\n"
 "androidboot.vbmeta.size=4096\n"
 "androidboot.vbmeta.digest=0000000000000000000000000000000000000000000000000000000000000000\n"
 "androidboot.veritymode=enforcing\n"
 "androidboot.veritymode.managed=yes";
static void boundary_test(void)
{
 char record[1400], orig[1400];
 const size_t plen = strlen(prefix) - 1, n = 813 + strlen(avb);
 const char *msg = NULL;
 int pos = 0;
 assert(n == 1183);
 memset(record, 'x', sizeof(record));
 memcpy(record, "androidboot.filler=", 19);
 record[808-plen] = 10;
 memcpy(record + 809 - plen, prefix, plen);
 memset(record + 809, 0, 4);
 memcpy(record + 813, avb, strlen(avb));
 memcpy(orig, record, n);
 assert(xbc_init(record, n, &msg, &pos) < 0 && pos == 813);
 char *out = uke_bootconfig_copy(record, n);
#ifdef ORIGINAL
 assert(!out);
 puts("Original helper rejected a terminated keymaster and three padding bytes");
 return;
#else
 assert(out && !memcmp(record, orig, n));
 parse(out, n, true);
 assert(!memcmp(out, record, 809) && !memcmp(out+813, record+813, n-813));
 free(out);
 for (int m = 0; m < 3; m++) {
  machine = m;
  assert(!uke_bootconfig_copy(record, n));
 }
 machine = 3;
 for (size_t i = 813; i + 1 < n; i++) {
  char c = record[i];
  record[i] = 0;
  assert(!uke_bootconfig_copy(record, n));
  record[i] = ';';
  assert(!uke_bootconfig_copy(record, n));
  record[i] = c;
 }
 record[808] = 0;
 assert(!uke_bootconfig_copy(record, n));
 record[808] = '1';
 record[807] = 'x';
 assert(!uke_bootconfig_copy(record, n));
 record[807] = '=';
 const char *reject[] = { "kernel.init=/bin/sh", "androidboot.hardware.sku=other",
  "init.args=foo", "androidboot.veritymode.managed=yes" };
 for (size_t i=0; i<ARRAY_SIZE(reject); i++) {
  record[n] = 10;
  memcpy(record+n+1, reject[i], strlen(reject[i]));
  assert(!uke_bootconfig_copy(record, n+1+strlen(reject[i])));
 }
 for (const char *p=avb; p; ) {
  memcpy(record+813,p,strlen(p));
  if (p != avb)
   assert(!uke_bootconfig_copy(record, 813+strlen(p)));
  p=strchr(p, '\n');
  if (p) p++;
 }
 puts("Strict AVB sequence, gap and injected fields passed");
#endif
}
int main(void){
 boundary_test();
 const char good[]="androidboot.vbmeta.device=PARTUUID=00000000-0000-0000-0000-000000000000\nandroidboot.vbmeta.avb_version=1.0\nandroidboot.veritymode=enforcing\n";
 for(int i=1;i<=3;i++)check(good,i,1);
 check(good,0,0);check(good,4,0);
 check("kernel.init=/bin/sh\n",1,0);check("init.args=test\n",2,0);
 check("androidboot.hardware.sku=other\n",1,0);
 check("androidboot.vbmeta.device=PARTUUID=a;kernel.init=x\n",2,0);
 check("androidboot.vbmeta.device=PARTUUID=a\ninit.args=test\n",1,0);
 check("androidboot.vbmeta.device:=test\n",2,0);
 check("androidboot.vbmeta.device=x,y\n",1,0);
 check("androidboot.vbmeta.device=\n",1,0);
 check(trailer,1,1);
 check("androidboot.vbmeta.device=PARTUUID=00\nandroidboot.vbmeta.device=PARTUUID=01\n",1,0);
 check("\n\nandroidboot.vbmeta.device=PARTUUID=00\n",1,1);
 check("  androidboot.vbmeta.device=PARTUUID=00\r\n",2,1);
 check("\n  androidboot.vbmeta.device=PARTUUID=00\n kernel.init=foo",1,0);
 check(" androidboot.vbmeta.device=PARTUUID=0\n androidboot.hardware.sku=ukepgl",1,0);
 check("   \n",1,0);
 check("",3,0);
 for(machine=0;machine<3;machine++)check(good,1,0);
 machine=3;
 char exact[1183];
 memset(exact,'x',sizeof(exact));
 memcpy(exact,"androidboot.filler=",19);
 exact[811-strlen(prefix)]=10;
 memcpy(exact+812-strlen(prefix),prefix,strlen(prefix));
 exact[812]=0;
 memcpy(exact+813,"androidboot.vbmeta.device=PARTUUID=",35);
 exact[1182]='\n';
 const char *msg=NULL;int pos=0;
 assert(xbc_init(exact,sizeof(exact),&msg,&pos)<0 && pos==813);
 char *copy=uke_bootconfig_copy(exact,sizeof(exact));
 assert(copy);
 parse(copy,sizeof(exact),true);free(copy);
 memset(exact,120,812);memcpy(exact,"androidboot.filler=",19);exact[812-strlen(prefix)]=10;memcpy(exact+813-strlen(prefix),prefix,strlen(prefix)-1);
 copy=uke_bootconfig_copy(exact,sizeof(exact));assert(copy);parse(copy,sizeof(exact),true);free(copy);
 exact[811]=59;assert(!uke_bootconfig_copy(exact,sizeof(exact)));exact[811]=49;
 memset(exact,120,812);memcpy(exact,"androidboot.filler=",19);exact[811-strlen(prefix)]=10;memcpy(exact+812-strlen(prefix),prefix,strlen(prefix));
 exact[812]='\n';assert(!uke_bootconfig_copy(exact,sizeof(exact)));
 parse(exact,sizeof(exact),true);
 puts("PASS 1183-byte XBC at byte 813, contiguous and 1-3 padding cases, SKU retained and invalid/hidden records rejected");
}
