// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#define V4L2_CID_FOCUS_ABSOLUTE 1
#define CN3927V_FOCUS_CONTROLS 2
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define clamp_t(type, value, lo, hi) ((type)((value)<(lo)?(lo):((value)>(hi)?(hi):(value))))

struct list_head { struct list_head *next, *prev; };
static void list_add(struct list_head *entry, struct list_head *head)
{
    entry->next = head->next;
    entry->prev = head;
    entry->next->prev = entry;
    head->next = entry;
}
static void list_del(struct list_head *entry)
{
    entry->next->prev = entry->prev;
    entry->prev->next = entry->next;
}
#define list_for_each_entry(pos, head, member) \
    for(struct list_head *link=(head)->next; link!=(head) && \
        ((pos)=container_of(link,__typeof__(*(pos)),member)); link=link->next)
static bool no_memory;
#define kzalloc_obj(obj) (no_memory ? NULL : calloc(1, sizeof(obj)))
#define kfree free
static void mutex_lock(bool *lock) { assert(!*lock); *lock=true; }
static void mutex_unlock(bool *lock) { assert(*lock); *lock=false; }
#define lockdep_assert_held(lock) assert(*(lock))

struct device { unsigned int refs, park, resumes; struct cn3927v *lens; };
struct v4l2_fh { int fixture_marker; };
struct v4l2_subdev { struct device *dev; };
struct v4l2_subdev_fh { struct v4l2_fh vfh; };
struct v4l2_ctrl_handler { bool *lock; };
struct v4l2_ctrl {
    struct v4l2_ctrl_handler *handler;
    int id, val, minimum, maximum;
    struct { int val; } cur;
    bool is_new;
};
struct cn3927v {
    struct v4l2_subdev sd;
    struct v4l2_ctrl_handler ctrls;
    struct list_head sessions;
    struct v4l2_ctrl *focus[CN3927V_FOCUS_CONTROLS];
    int near_direction;
    int *map;
    bool initialized, needs_park, position_known;
};
static struct cn3927v lens;
static struct device device;
static struct v4l2_ctrl absolute, relative;
static struct v4l2_subdev_fh passive, writer, second;
static bool handler_lock;
static int transport_error;
static int pm_runtime_resume_and_get(struct device *dev)
{
    if (!dev->refs) {dev->resumes++; dev->lens->initialized=true;}
    dev->refs++;
    return 0;
}
static int pm_runtime_get_if_in_use(struct device *dev)
{
    if (!dev->refs) return 0;
    dev->refs++;
    return 1;
}
static void pm_runtime_put(struct device *dev)
{
    assert(dev->refs>0);
    if (--dev->refs) return;
    dev->park+=dev->lens->needs_park;
    dev->lens->initialized=false;
    dev->lens->needs_park=false;
    dev->lens->position_known=false;
}
static int uke_cn3927v_set_position(int *map, int val)
{
    if (!transport_error) *map=val;
    return transport_error;
}
#include "actual-focus-session.inc"

static int issue(struct v4l2_subdev_fh *session, bool is_relative, int value)
{
    int rc;
    mutex_lock(lens.ctrls.lock);
    absolute.val=is_relative ? absolute.cur.val : value;
    absolute.is_new=!is_relative;
    relative.val=is_relative ? value : 0;
    relative.is_new=is_relative;
    rc=cn3927v_try_ctrl(&absolute);
    if (!rc)
        rc=session ? cn3927v_set_ctrl_fh(&absolute, &session->vfh) :
            cn3927v_set_ctrl(&absolute);
    if (!rc) absolute.cur.val=absolute.val;
    mutex_unlock(lens.ctrls.lock);
    return rc;
}
int main(void)
{
    int position=0;
    lens=(struct cn3927v){
        .sd={.dev=&device},.ctrls={.lock=&handler_lock},.map=&position,
        .focus={&absolute,&relative},.near_direction=1,
    };
    lens.sessions=(struct list_head){&lens.sessions,&lens.sessions};
    device.lens=&lens;
    absolute=(struct v4l2_ctrl){
        .handler=&lens.ctrls,.id=V4L2_CID_FOCUS_ABSOLUTE,
        .minimum=100,.maximum=500,.cur={.val=200},
    };
    assert(cn3927v_open(&lens.sd,&passive)==0);
    assert(cn3927v_open(&lens.sd,&writer)==0);
    assert(cn3927v_open(&lens.sd,&second)==0);
    assert(!device.refs && !device.resumes);
    assert(issue(&writer,true,1)==-EAGAIN && !device.refs);
    assert(issue(&writer,false,220)==0 && position==220 && device.refs==1);
    assert(issue(&writer,false,220)==0 && device.refs==1);
    assert(issue(&second,true,0)==0 && device.refs==1);
    assert(issue(&writer,true,4)==0 && position==224 && device.refs==1);
    assert(issue(&second,false,240)==0 && position==240 && device.refs==2);
    assert(cn3927v_close(&lens.sd,&writer)==0 && device.refs==1 && device.park==0);
    assert(cn3927v_close(&lens.sd,&second)==0 && !device.refs && device.park==1);

    assert(cn3927v_open(&lens.sd,&writer)==0);
    transport_error=-EREMOTEIO;
    assert(issue(&writer,false,260)==-EREMOTEIO && !device.refs && device.park==2);
    transport_error=0;
    assert(issue(NULL,false,270)==0 && !device.refs && device.park==3);
    assert(issue(&writer,false,280)==0 && device.refs==1);
    transport_error=-EIO;
    assert(issue(&writer,false,290)==-EIO && device.refs==1);
    assert(!lens.position_known);
    assert(cn3927v_close(&lens.sd,&writer)==0 && !device.refs && device.park==4);
    assert(cn3927v_close(&lens.sd,&passive)==0 && !device.refs);
    assert(lens.sessions.next==&lens.sessions && lens.sessions.prev==&lens.sessions);
    no_memory=true;
    assert(cn3927v_open(&lens.sd,&passive)==-ENOMEM && !device.refs);
    puts("PASS: focus owner release with passive open, two owners, zero relative step, stale idle step, write failures, kernel set and allocation failure");
}
