#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
f=$1/drivers/usb/typec/ucsi/ucsi.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{check,check.c}; rmdir "$tmp"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
typedef unsigned char u8;
typedef unsigned int u32;
struct work { int queued; };
struct ucsi_connector { struct work work; };
struct ucsi {
 unsigned long flags;
 int ntfy,complete;
 struct {unsigned num_connectors;} cap;
 struct ucsi_connector *connector;
 struct {void *of_node;} *dev;
};
static bool machine,node,frozen;
static int transfers,normal;
static struct work *saved;
#define of_machine_is_compatible(n) (machine && !strcmp(n,"xiaomi,uke"))
#define of_device_is_compatible(d,n) ((d) && node && !strcmp(n,"xiaomi,uke-typec-pmic-glink"))
#define dev_dbg(...) do {}while(0)
#define dev_err(...) do {}while(0)
#define dev_warn_ratelimited(...) do {}while(0)
#define UCSI_ENABLE_NTFY_CONNECTOR_CHANGE 1
#define EVENT_PENDING 0
#define COMMAND_PENDING 1
#define ACK_PENDING 2
#define UCSI_CCI_CONNECTOR(x) ((x)&15)
#define UCSI_CCI_BUSY 16
#define UCSI_CCI_COMMAND_COMPLETE 32
#define UCSI_CCI_ACK_COMPLETE 64
#define complete(p) (++*(p))
#define system_freezable_wq 1
static int test_and_set_bit(int n,unsigned long *b) {int old=(*b>>n)&1;*b|=1ul<<n;return old;}
static int test_and_clear_bit(int n,unsigned long *b) {int old=(*b>>n)&1;*b&=~(1ul<<n);return old;}
static void run(struct work *w) {assert(w->queued);w->queued=0;transfers++;}
static void queue_work(int q,struct work *w) {
 assert(q==system_freezable_wq&&!w->queued);
 w->queued=1;
 if(frozen)saved=w;else run(w);
}
static void schedule_work(struct work *w){normal++;w->queued=1;run(w);}
C
sed -n '/^static bool ucsi_uke_freeze_connector(/,/^}/p; /^void ucsi_connector_change(/,/^}/p' "$f"
sed -n '/^void ucsi_notify_common(/,/^}/p' "$f"
cat <<'C'
int main(void) {
 struct ucsi_connector c={};
 struct ucsi u={.connector=&c,.cap={1}};
 typeof(*u.dev) d={.of_node=&c};u.dev=&d;
 machine=node=frozen=true;
 ucsi_connector_change(&u,1);u.ntfy=1;
 ucsi_notify_common(&u,1|UCSI_CCI_BUSY);ucsi_connector_change(&u,0);ucsi_connector_change(&u,2);
 assert(!u.flags&&!transfers&&!saved);
 u.flags=6;
 ucsi_notify_common(&u,1|UCSI_CCI_COMMAND_COMPLETE|UCSI_CCI_ACK_COMPLETE);
 assert(u.complete==2 && u.flags==1 && !transfers && saved==&c.work);
 for(int i=0;i<100;i++)ucsi_notify_common(&u,1);
 assert(!transfers&&!normal&&c.work.queued);
 frozen=false;run(saved);saved=NULL;assert(transfers==1);
 for(int i=0;i<4;i++) {
  machine=i&1;node=i&2;u.flags=0;ucsi_connector_change(&u,1);
 }
 assert(transfers==5&&normal==3);
 puts("PASS connector hold, duplicate events, ACK and command progress, thaw and other platforms");
}
C
} >"$tmp/check.c"
for cc in gcc clang;do
 "$cc" -O2 -Wall -Werror "$tmp/check.c" -o "$tmp/check"
 "$tmp/check"
done
