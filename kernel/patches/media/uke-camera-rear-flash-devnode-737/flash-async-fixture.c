/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#define GFP_KERNEL 0
#define MEDIA_ENT_F_FLASH 3
#define LED_DEV_CAP_FLASH 1
#define LED_FAULT_INPUT_VOLTAGE 1
#define LED_FAULT_OVER_CURRENT 2
#define LED_FAULT_SHORT_CIRCUIT 4
#define LED_FAULT_OVER_TEMPERATURE 8
#define LED_FAULT_TIMEOUT 16
#define V4L2_ASYNC_MATCH_TYPE_FWNODE 1
#define TORCH_IRES_UA 5000
#define UA_PER_MA 1000
#define TORCH_CURRENT_DEFAULT_UA 200000
#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define IS_ERR_OR_NULL(p) (!(p) || IS_ERR(p))
#define dev_dbg(...) ((void)0)
#define list_empty(head) (!*(head))
#define list_add(entry, head) ((void)(entry), *(head) = 1)
#define list_move(entry, head) ((void)(entry), (void)(head))
#define strscpy(dst, src, size) snprintf(dst, size, "%s", src)
#define EXPORT_SYMBOL_GPL(name)

struct fwnode_handle { int refs; };
struct device { struct fwnode_handle *fwnode; struct { const char *name; } kobj; };
struct led_classdev { unsigned flags; struct device *dev; };
struct led_classdev_flash { struct led_classdev led_cdev; };
struct led_flash_setting { u32 min, max, step, val; };
struct v4l2_flash_ops { int unused; };
struct v4l2_device { int unused; };
struct v4l2_subdev_ops { int unused; };
struct v4l2_subdev_internal_ops { int unused; };
struct v4l2_ctrl_handler { int live; };
struct media_entity { int function, live; };
struct v4l2_subdev {
    struct device *dev;
    struct fwnode_handle *fwnode;
    const struct v4l2_subdev_internal_ops *internal_ops;
    struct v4l2_ctrl_handler *ctrl_handler;
    struct media_entity entity;
    char name[32];
    unsigned flags;
    int asc_list, owner;
};
struct v4l2_async_notifier { struct v4l2_subdev *sd; int done_list; };
struct v4l2_async_connection {
    struct { int type; } match;
    int asc_entry, asc_subdev_entry;
    struct v4l2_subdev *sd;
};

#include "flash-types.h"

struct qcom_flash_data { struct v4l2_flash *v4l2_flash[2]; unsigned leds_count; };
struct qcom_flash_led {
    struct qcom_flash_data *flash_data;
    struct led_classdev_flash flash;
    unsigned chan_count, max_torch_current_ma;
    bool uke_paired_torch;
};

static const struct v4l2_subdev_internal_ops v4l2_flash_subdev_internal_ops = {0};
static const struct v4l2_subdev_ops v4l2_flash_subdev_ops = {0};
static const struct v4l2_flash_ops qcom_v4l2_flash_ops = {0};
static struct v4l2_flash instance;
static struct v4l2_flash_config last_config;
static struct v4l2_subdev sensor;
static struct v4l2_device media;
static struct v4l2_async_notifier notifier;
static struct v4l2_async_connection connection;
static struct fwnode_handle lamp_node, device_node;
static struct device device = { .fwnode = &device_node, .kobj.name = "uke:white:torch" };
static bool allocation_fail, bind_now;
static int entity_error, control_error, link_error, node_error;
static char trace[40];

static void record(char event)
{
    size_t length = strlen(trace);

    assert(length < sizeof(trace) - 1);
    trace[length] = event;
}

static void *devm_kzalloc(struct device *dev, size_t size, int flags)
{
    assert(dev == &device && size == sizeof(instance) && flags == GFP_KERNEL);
    record('m');
    memset(&instance, 0, sizeof(instance));
    return allocation_fail ? NULL : &instance;
}

static struct fwnode_handle *dev_fwnode(struct device *dev) { return dev->fwnode; }

static void v4l2_subdev_init(struct v4l2_subdev *sd, const struct v4l2_subdev_ops *ops)
{
    assert(sd == &instance.sd && ops == &v4l2_flash_subdev_ops);
}

static int media_entity_pads_init(struct media_entity *entity, int pads, void *unused)
{
    assert(!pads && !unused);
    record('e');
    entity->live = !entity_error;
    return entity_error;
}

static void media_entity_cleanup(struct media_entity *entity)
{
    assert(entity->live);
    record('E');
    entity->live = false;
}

static int v4l2_flash_init_controls(struct v4l2_flash *flash, struct v4l2_flash_config *cfg)
{
    record('c');
    last_config = *cfg;
    if (control_error)
        return control_error;
    flash->hdl.live = true;
    flash->sd.ctrl_handler = &flash->hdl;
    return 0;
}

static void v4l2_ctrl_handler_free(struct v4l2_ctrl_handler *hdl)
{
    assert(hdl->live);
    record('C');
    hdl->live = false;
}

static void fwnode_handle_get(struct fwnode_handle *node) { record('f'); ++node->refs; }
static void fwnode_handle_put(struct fwnode_handle *node) { record('F'); --node->refs; }

static int __v4l2_device_register_subdev(struct v4l2_device *vdev,
                                        struct v4l2_subdev *sd, int owner)
{
    assert(vdev == &media && sd == &instance.sd && !owner);
    record('r');
    return 0;
}

static int v4l2_async_nf_call_bound(struct v4l2_async_notifier *nf, struct v4l2_subdev *sd,
                                  struct v4l2_async_connection *asc)
{
    assert(nf == &notifier && sd == &instance.sd && asc == &connection);
    record('b');
    return 0;
}

static int v4l2_async_create_ancillary_links(struct v4l2_async_notifier *nf,
                                            struct v4l2_subdev *sd)
{
    assert(sd->entity.function == MEDIA_ENT_F_FLASH);
    if (nf->sd)
        record('a');
    return link_error;
}

static int v4l2_device_register_subdev_node(struct v4l2_subdev *sd)
{
    assert(sd->flags & V4L2_SUBDEV_FL_HAS_DEVNODE);
    record('n');
    return node_error;
}

static void v4l2_async_nf_call_unbind(struct v4l2_async_notifier *nf, struct v4l2_subdev *sd,
                                    struct v4l2_async_connection *asc)
{
    assert(nf == &notifier && sd == &instance.sd && asc == &connection);
    record('u');
}

static void v4l2_device_unregister_subdev(struct v4l2_subdev *sd)
{
    assert(sd == &instance.sd);
    record('d');
}

#include "async-match.h"

static int bind_flash(struct v4l2_subdev *sd)
{
    return v4l2_async_match_notify(&notifier, &media, sd, &connection);
}

static int v4l2_async_register_subdev(struct v4l2_subdev *sd)
{
    unsigned flags = V4L2_SUBDEV_FL_HAS_DEVNODE;

    if (last_config.register_ancillary_devnode)
        flags |= V4L2_SUBDEV_FL_ASYNC_DEVNODE;
    assert(sd->flags == flags && sd->fwnode->refs == 1);
    record('s');
    return bind_now ? bind_flash(sd) : 0;
}

static void v4l2_async_unregister_subdev(struct v4l2_subdev *sd)
{
    assert(sd == &instance.sd);
    record('S');
    connection.sd = NULL;
}

#include "flash-implementation.h"

static void reset(bool ready, bool nested)
{
    memset(trace, 0, sizeof(trace));
    memset(&connection, 0, sizeof(connection));
    notifier = (struct v4l2_async_notifier){ .sd = nested ? &sensor : NULL };
    bind_now = ready;
    allocation_fail = false;
    entity_error = control_error = link_error = node_error = 0;
    assert(!lamp_node.refs && !device_node.refs);
}

static void probe(bool paired, bool flash_capable, int expected)
{
    struct qcom_flash_data data = { .leds_count = 1 };
    struct qcom_flash_led led = {
        .flash_data = &data,
        .flash.led_cdev = {
            .flags = flash_capable ? LED_DEV_CAP_FLASH : 0,
            .dev = &device,
        },
        .chan_count = 2,
        .max_torch_current_ma = 20,
        .uke_paired_torch = paired,
    };

    assert(qcom_flash_v4l2_init_disabled(&device, &led, &lamp_node) == 0);
    assert(!data.v4l2_flash[1] && !trace[0]);
    assert(qcom_flash_v4l2_init(&device, &led, &lamp_node) == expected);
    if (expected || !flash_capable) {
        assert(!data.v4l2_flash[1] && !lamp_node.refs && !connection.sd);
        return;
    }

    assert(!data.v4l2_flash[0] && data.v4l2_flash[1] == &instance);
    assert(last_config.register_ancillary_devnode == paired);
    assert(last_config.has_external_strobe == !paired);
    assert(last_config.intensity.min == 10000 && last_config.intensity.step == 10000);
    assert(last_config.intensity.max == 20000 && last_config.intensity.val == 20000);
    if (!bind_now)
        assert(bind_flash(&instance.sd) == 0);
    assert(connection.sd == &instance.sd && lamp_node.refs == 1);
    v4l2_flash_release(data.v4l2_flash[1]);
    assert(!lamp_node.refs && !connection.sd);
}

static void expect_trace(const char *expected)
{
    if (strcmp(trace, expected))
        fprintf(stderr, "Expected %s, got %s\n", expected, trace);
    assert(!strcmp(trace, expected));
}

int main(void)
{
    struct v4l2_flash_config off = { .has_external_strobe = 1 };
    struct v4l2_flash *flash;

    reset(true, true);
    probe(true, true, 0);
    expect_trace("mecfsrbanSFCE");

    reset(false, true);
    probe(true, true, 0);
    expect_trace("mecfsrbanSFCE");

    reset(true, true);
    probe(false, true, 0);
    expect_trace("mecfsrbaSFCE");

    reset(true, false);
    probe(true, true, 0);
    expect_trace("mecfsrbSFCE");

    reset(true, true);
    probe(true, false, 0);
    expect_trace("");

    reset(true, true);
    flash = v4l2_flash_indicator_init(&device, NULL, NULL, &off);
    assert(flash == &instance && instance.sd.fwnode == &device_node);
    assert(!last_config.register_ancillary_devnode && last_config.has_external_strobe);
    v4l2_flash_release(flash);
    expect_trace("mecfsrbaSFCE");

    reset(true, true);
    assert(PTR_ERR(v4l2_flash_init(&device, &lamp_node, NULL, NULL, NULL)) == -EINVAL);
    expect_trace("");

    reset(true, true);
    allocation_fail = true;
    probe(true, true, -ENOMEM);
    expect_trace("m");

    reset(true, true);
    entity_error = -EIO;
    probe(true, true, -EIO);
    expect_trace("me");

    reset(true, true);
    control_error = -EINVAL;
    probe(true, true, -EINVAL);
    expect_trace("mecE");

    reset(true, true);
    link_error = -EIO;
    probe(true, true, -EIO);
    expect_trace("mecfsrbaudFCE");

    reset(true, true);
    node_error = -ENFILE;
    probe(true, true, -ENFILE);
    expect_trace("mecfsrbanudFCE");

    puts("PASS paired flash async binding and cleanup (12 cases)");
}
