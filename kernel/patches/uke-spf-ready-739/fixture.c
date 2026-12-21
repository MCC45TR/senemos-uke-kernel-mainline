// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <errno.h>
#include <stdint.h>
#include <limits.h>
typedef uint32_t u32;
struct gpr_pkt { struct { u32 token, opcode; } hdr; };
struct endpoint { struct { int callback; } svc; };
struct result { u32 opcode, status; };
struct q6apm { struct result result; int state_lock; struct endpoint *gdev; int state; u32 state_token; };
enum path { READY, WAIT, LOST, DOWN, BAD, LATE, SEND, REJECT, STALE, SINGLE };
static unsigned long jiffies, waited;
static u32 apm_state_token;
static int sends, errors, retries;
static enum path path;
#define HZ 250
#define guard(type) mock_guard
#define mock_guard(x) ((void)0)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define atomic_inc_return(p) (++*(p))
#define time_before(x,y) ((long)((x)-(y))<0)
#define dev_dbg(...) (++retries)
#define dev_err(...) (++errors)
#define spin_lock_irqsave(x,y) ((y)=1)
#define spin_unlock_irqrestore(x,y) ((void)(y))
#define wait_event_timeout(w,c,t) do { if (!(c)) reply(apm,t); } while (0)
static int gpr_send_pkt(struct endpoint *g, struct gpr_pkt *pkt)
{
    assert(g->svc.callback && pkt->hdr.token && pkt->hdr.opcode==0x1001021);
    assert(pkt->hdr.token==apm_state_token);
    ++sends;
    if (path==SEND) return -ENOSPC;
    return 24;
}
#define APM_CMD_RSP_GET_SPF_STATE 0x02001007
#define APM_CMD_GET_SPF_STATE 0x01001021
#define GPR_BASIC_RSP_RESULT 0x02001005
#define wake_up(ptr) ((void)0)
static int deliver(struct q6apm *apm, u32 token, int basic, u32 value, int size)
{
    struct result header={basic ? GPR_BASIC_RSP_RESULT : APM_CMD_RSP_GET_SPF_STATE, token};
    struct { u32 opcode, token; } h={header.opcode, token}, *hdr=&h;
    struct result r={basic ? APM_CMD_GET_SPF_STATE : value, basic ? value : 0}, *result=&r;
    struct { void *payload; int payload_size; } d={result,size}, *data=&d;
    unsigned long flags;
    switch(hdr->opcode) {
#include "response.inc"
        }
        break;
    }
    return 0;
}
static void reply(struct q6apm *apm, unsigned long ticks)
{
    assert(ticks==5*HZ/2);
    if (path==BAD) {
        assert(deliver(apm,apm->state_token,0,2,4)==-EINVAL);
        assert(deliver(apm,apm->state_token,0,1,3)==-EINVAL);
        assert(deliver(apm,apm->state_token,1,0,8)==0);
        assert(apm->state_token);
    }
    if (path==STALE && sends==2) {
        assert(deliver(apm,apm->state_token-1,0,1,4)==0);
        assert(apm->state_token);
    }
    if (path==LOST || path==BAD || path==DOWN || path==LATE ||
        (path==STALE && sends==2) || (sends==1 && (path==WAIT || path==STALE))) {
        waited+=ticks;
        jiffies+=ticks;
        if (path==DOWN) apm->gdev->svc.callback=0;
        if (path==LATE) jiffies+=5*HZ;
        return;
    }
    u32 token=apm->state_token;
    assert(!deliver(apm,token,path==REJECT,path==SINGLE ? 0 : 1,path==REJECT ? 8 : 4));
    assert(!apm->state_token);
    assert(!deliver(apm,token,0,0,4));
}
/* DRIVER */
int main(void)
{
    for (int wrap=0;wrap<2;wrap++)
    for (path=READY;path<=SINGLE;path++) {
        struct endpoint g={{1}};
        struct q6apm apm={.gdev=&g};
        struct gpr_pkt pkt={.hdr.opcode=0x1001021};
        jiffies=wrap ? ULONG_MAX-51 : 1;
        apm_state_token=wrap ? UINT32_MAX : 0;
        sends=waited=errors=retries=0;
        int ret=q6apm_uke_query_state(&apm,&pkt);
        int two=path==WAIT || path==LOST || path==BAD || path==STALE;
        assert(sends==1+two && waited<=5*HZ && !apm.state_token);
        assert(retries==two+(path==DOWN));
        assert(apm_state_token==(u32)sends);
        switch(path) {
        case READY: case WAIT: assert(ret==1 && !errors); break;
        case SINGLE: assert(ret==0 && !errors); break;
        case REJECT: assert(ret==-EREMOTEIO && errors==1);break;
        case SEND: assert(ret==-ENOSPC && !errors);break;
        case DOWN: assert(ret==-ENODEV && !errors);break;
        default: assert(ret==-ETIMEDOUT && errors==1);
        }
    }
    puts("SPF: deadline, first or second response, defer, rejection, removal, loss and wrap passed");
}
