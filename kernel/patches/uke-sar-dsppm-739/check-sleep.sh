#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
src=$(realpath "$1")/drivers/soc/qcom/uke_sleepmon.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{main.c,main.o,test}; rmdir "$tmp"' EXIT
cd "$tmp"
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <sys/types.h>
typedef unsigned char u8;
typedef uint32_t u32, __le32;
typedef unsigned long long u64, __le64;
typedef unsigned spinlock_t;
struct mutex { int held; };
struct completion { int done; };
struct device { void *priv; };
struct rpmsg_device { struct device dev; void *ept; };
#define dev_get_drvdata(d) ((d)->priv)
#define container_of(d, type, member) ((type *)(d))
#define cpu_to_le32(x) (x)
#define get_unaligned_le32(p) (*(p))
#define get_unaligned_le64(p) (*(p))
#define spin_lock_irqsave(l,f) do {assert(!*(l));++*(l);f=1;} while(0)
#define spin_unlock_irqrestore(l,f) do {assert(*(l) && f);--*(l);} while(0)
#define complete(c) ((c)->done++)
#define reinit_completion(c) ((c)->done=0)
#define wait_for_completion_timeout(c,t) ((void)(c))
#define mutex_trylock(m) (!(m)->held && ++(m)->held)
#define mutex_unlock(m) ((m)->held--)
#define sysfs_emit(b,...) snprintf((b),4096,__VA_ARGS__)
struct device_attribute;
static int rpmsg_trysend(void *, void *, int);
C
sed -n '/^#define UKE_SLEEP_VERSION/,/^static ssize_t sleepmon_state_show/{ /^static ssize_t sleepmon_state_show/!p; }
        /^static ssize_t dsppm_summary_show/,/^}/p' "$src"
cat <<'C'
static struct uke_sleep state;
static struct rpmsg_device rp = { .dev.priv = &state };
static struct uke_sleep_reply reply;
static int scene, sends;
static void receive(int feature) {
	reply.feature = feature;
	assert(!uke_sleep_rx(&rp, &reply, sizeof(reply), NULL, 0));
}
static int rpmsg_trysend(void *ept, void *payload, int length) {
	const uint32_t expected[] = {16,2,2,1};
	assert(!state.lock && length == sizeof(expected));
	assert(!memcmp(payload, expected, length));
	sends++;
	switch(scene) {
	case 1: return -EBUSY;
	case 2: return 0;
	case 3: receive(1); break;
	default: receive(2);
	}
	return 0;
}
int main(void) {
	char buf[4096]={0};
#define read_summary() dsppm_summary_show(&rp.dev, NULL, buf)
	assert(read_summary()==-EOPNOTSUPP && !sends);
	receive(1);
	assert(state.bad==1 && !state.version);
	reply.size=sizeof(reply);
	reply.version=1;
	receive(1);
	assert(read_summary()==-EOPNOTSUPP && !sends);
	reply.version=2;
	receive(1);
	reply.result=1;
	reply.count=4;
	reply.mips=8;
	assert(read_summary()>0 && strstr(buf,"clients=4 mips=8"));
	receive(5);
	assert(sends==1);
	reply.version=0;
	reply.revision=1;
	reply.count=3;
	assert(read_summary()>0 && strstr(buf,"clients=3 mips=8"));
	reply.revision=2;
	assert(read_summary()==-EPROTO);
	reply.version=3;
	assert(read_summary()==-EPROTO);
	reply.version=2;
	reply.count=17;
	assert(read_summary()==-EPROTO);
	reply.count=1;
	reply.result=2;
	assert(read_summary()==-EPROTO);
	scene=1;
	assert(read_summary()==-EBUSY);
	scene=2;
	assert(read_summary()==-ETIMEDOUT);
	receive(2);
	assert(state.late==1 && read_summary()==-ESTALE && sends==8);
	memset(&state,0,sizeof(state));
	receive(1);
	scene=3;
	assert(read_summary()==-ECONNRESET);
	assert(read_summary()==-ESTALE && !state.read_lock.held);
}
C
} >main.c
for cc in gcc clang; do
 "$cc" -std=gnu23 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare -fsanitize=undefined -fno-sanitize-recover -c main.c
 gcc -fsanitize=undefined -o test main.o
 ./test
 echo "PASS $cc: v2 DSPPM summary, refusal, timeout and restart"
done
