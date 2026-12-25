#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dir=$(realpath "$1")/drivers/media/platform/qcom/iris
tmp=$(mktemp -d)
trap 'unlink "$tmp/test" 2>/dev/null || :; unlink "$tmp/main.o" 2>/dev/null || :; unlink "$tmp/main.c" 2>/dev/null || :; rmdir "$tmp"' EXIT
cd "$tmp"
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#define HZ 250
#define DEFAULT_FPS 30
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define V4L2_TYPE_IS_CAPTURE(t) ((t)==9)
#define V4L2_PIX_FMT_NV12 10
#define V4L2_PIX_FMT_VP9 11
#define DECODER 1
#define IRIS_INST_INPUT_STREAMING 2
#define IRIS_INST_SUB_LOAD_RESOURCES 128
#define IRIS_INST_SUB_FIRST_IPSC 1
#define V4L2_EVENT_SOURCE_CHANGE 5
#define V4L2_EVENT_SRC_CH_RESOLUTION 6
static int sm7675_data, waits, mode, events;
struct vb2_queue { int type; };
struct v4l2_m2m_ctx { bool active; int ready; };
struct v4l2_event { int type; struct {struct {int changes;} src_change;} u; };
struct iris_core { int *iris_platform_data; };
struct fmt {struct {struct {int pixelformat;} pix_mp;} fmt;};
struct iris_inst {
 int domain, state, sub_state, lock, ctx_q_lock, codec, fh, vp9_header;
 bool vp9_header_pending;
 struct v4l2_m2m_ctx *m2m_ctx;
 struct fmt *fmt_dst;
 struct iris_core *core;
};
static struct iris_inst st;
static struct vb2_queue cap={9},src={10};
static struct vb2_queue *v4l2_m2m_get_src_vq(struct v4l2_m2m_ctx *ctx)
{ assert(ctx==st.m2m_ctx);return &src; }
static int vb2_is_streaming(struct vb2_queue *q)
{ assert(q==&src);return st.m2m_ctx->active; }
#define v4l2_m2m_num_src_bufs_ready(ctx) ((ctx)->ready)
#define lockdep_assert_held(ptr) assert(*(ptr)==1)
static void mutex_lock(int *p){ assert(!*p);*p=1; }
static void mutex_unlock(int *p){ assert(*p);*p=0; }
static void complete_all(int *p){ assert(st.lock);*p=1; }
static void reinit_completion(int *p){ assert(st.lock);*p=0; }
static void v4l2_event_queue_fh(int *fh,struct v4l2_event *e)
{ assert(fh==&st.fh && e->type==5 && e->u.src_change.changes==6); events++; }
C
sed -n '/^void iris_vdec_src_change(/,/^}/p' "$dir/iris_vdec.c"
echo 'static void arm(struct iris_inst *inst) {'
sed -n '/inst->vp9_header_pending = inst->core/,/reinit_completion(.*vp9_header/p' "$dir/iris_vdec.c"
echo '}'
cat <<'C'
static int wait_for_completion_timeout(int *p,int max)
{
 assert(!st.lock && st.ctx_q_lock && p==&st.vp9_header && !*p && max==9);
 waits++;
 if (!mode) return 0;
 mutex_lock(&st.lock);
 if(mode==1){ st.sub_state=1;iris_vdec_src_change(&st);assert(*p); }
 else st.state=99;
 mutex_unlock(&st.lock);
 return *p;
}
C
sed -n '/^static void iris_wait_vp9_header(/,/^}/p' "$dir/iris_vb2.c"
cat <<'C'
int main(void)
{
 struct iris_core core={0};struct fmt dst={0};struct v4l2_m2m_ctx ctx={true,1};
 st=(struct iris_inst){.fmt_dst=&dst,.m2m_ctx=&ctx,.core=&core,.lock=1,.ctx_q_lock=1};
 for(unsigned i=0;i<1024;i++){
  st.domain=!!(i&1);st.state=i&2?2:3;st.codec=i&4?11:1;
  core.iris_platform_data=i&8?&sm7675_data:NULL;
  dst.fmt.pix_mp.pixelformat=i&16?10:1;ctx.ready=!!(i&32);
  st.sub_state=i&64?2:i&128?128:0;
  waits=0;arm(&st);
  iris_wait_vp9_header(&st,i&256?&src:&cap,!!(i&512));
  assert(waits==((i&~128U)==63) && st.lock);
 }
 st.domain=1;st.state=2;st.codec=11;st.sub_state=0;ctx.ready=1;
 dst.fmt.pix_mp.pixelformat=10;core.iris_platform_data=&sm7675_data;
 for(mode=0;mode<3;mode++){
  events=waits=0;st.state=2;st.sub_state=0;
  arm(&st);iris_wait_vp9_header(&st,&cap,0);
  assert(waits==1 && st.lock && !st.vp9_header_pending);
  assert(events==(mode==1) && (st.state==99)==(mode==2));
  iris_wait_vp9_header(&st,&cap,0);assert(waits==1);
 }
 st.state=2;st.sub_state=1;arm(&st);iris_vdec_src_change(&st);st.sub_state=0;
 iris_wait_vp9_header(&st,&cap,0);assert(waits==1 && !st.vp9_header_pending);
 arm(&st);assert(!st.vp9_header);st.sub_state=2;iris_vdec_src_change(&st);
 assert(!st.vp9_header && st.vp9_header_pending);
}
C
} >main.c
for cc in gcc clang; do
 "$cc" -std=gnu23 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover -c main.c
 gcc -fsanitize=undefined -o test main.o
 ./test
 echo "PASS $cc Uke VP9 initial source change, timeout, restart and 1024 allocation cases"
done
