#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Execute the extracted small classifiers and GPR receive/retirement transition.
set -euo pipefail
tree=$(realpath -e "${1:?Pass the prepared Linux source tree}")
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT

extract() {
    awk -v name="$2" '
        !copy && $0 ~ ("^[a-z].* " name "\\(") { copy = 1 }
        copy { print }
        copy && /^}/ { found = 1; exit }
        END { if (!found) exit 1 }
    ' "$tree/$1"
}
extract drivers/bluetooth/hci_qca.c qca_baudrate_complete > "$work/transport.inc"
extract drivers/bluetooth/hci_qca.c qca_baudrate_status_failed >> "$work/transport.inc"
sed -n '/^static struct device_node \*parse_interconnects(/,/^}/p' "$tree/drivers/of/property.c" >> "$work/transport.inc"
extract drivers/soc/qcom/apr.c gpr_free_port > "$work/router.inc"
extract drivers/soc/qcom/apr.c apr_rxwq >> "$work/router.inc"

cat > "$work/transport.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
struct hci_event_hdr { u8 evt, plen; } __attribute__((packed));
struct hci_ev_cmd_complete { u8 ncmd; uint16_t opcode; } __attribute__((packed));
struct sk_buff { const u8 *data; size_t len; };
#define HCI_EV_CMD_COMPLETE 0x0e
#define QCA_SET_BAUDRATE_OPCODE 0xfc48
#define QCA_BAUDRATE_UNKNOWN_COMMAND 0x01
#define le16_to_cpu(value) (value)
struct device_node { struct device_node *parent; unsigned int compatible; };
static bool machine_uke, machine_cliffs;
static unsigned int parsed;
static struct device_node supplier;
static bool of_device_is_compatible(const struct device_node *node, const char *compatible)
{
    if (!strcmp(compatible, "qcom,qsmmuv500-tbu"))
        return node->compatible & 1;
    if (!strcmp(compatible, "qcom,qtb500"))
        return node->compatible & 2;
    assert(!strcmp(compatible, "qcom,sm7675-boot-smmu"));
    return node->compatible & 4;
}
static bool of_machine_is_compatible(const char *compatible)
{
    return !strcmp(compatible, "xiaomi,uke") ? machine_uke : machine_cliffs;
}
static struct device_node *parse_prop_cells(struct device_node *node, const char *property,
                                             int index, const char *expected, const char *cells)
{
    assert(node && index == 2 && !strcmp(expected, "interconnects"));
    assert(!strcmp(cells, "#interconnect-cells"));
    ++parsed;
    return !strcmp(property, expected) ? &supplier : NULL;
}
#include "transport.inc"

int main(void)
{
    u8 data[] = {HCI_EV_CMD_COMPLETE, 4, 1, 0x48, 0xfc, 0};
    u8 status = 44;
    struct sk_buff skb = {data, sizeof(data)};
    assert(qca_baudrate_complete(&skb, &status) && status == 0);
    assert(!qca_baudrate_status_failed(status));
    data[5] = 1;
    assert(qca_baudrate_complete(&skb, &status) && !qca_baudrate_status_failed(status));
    data[5] = 12;
    assert(qca_baudrate_complete(&skb, &status) && qca_baudrate_status_failed(status));
    data[3] = 0;
    assert(!qca_baudrate_complete(&skb, &status));
    data[3] = 0x48;
    data[0] = 0xff;
    assert(!qca_baudrate_complete(&skb, &status));
    data[0] = HCI_EV_CMD_COMPLETE;
    data[1] = 3;
    assert(!qca_baudrate_complete(&skb, &status));
    data[1] = 4;
    skb.len--;
    assert(!qca_baudrate_complete(&skb, &status));

    for (unsigned int bits = 0; bits < 32; ++bits) {
        struct device_node parent = {.compatible = (bits & 4)};
        struct device_node child = {.parent = &parent, .compatible = (bits & 3)};
        machine_uke = bits & 8;
        machine_cliffs = bits & 16;
        parsed = 0;
        assert(parse_interconnects(&child, "interconnects", 2) ==
               (bits == 31 ? NULL : &supplier));
        assert(parsed == (bits == 31 ? 0 : 1));
    }
    struct device_node node = {.compatible = 3};
    assert(parse_interconnects(&node, "other-property", 2) == NULL);
    assert(parse_interconnects(&node, "interconnects", 2) == &supplier);
}
C

cat > "$work/router.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD(name) struct list_head name = {&(name), &(name)}
#define container_of(p, type, member) ((type *)((char *)(p) - offsetof(type, member)))
static void list_init(struct list_head *head) { head->next = head->prev = head; }
static void list_add_tail(struct list_head *node, struct list_head *head)
{
    node->prev = head->prev;
    node->next = head;
    head->prev->next = node;
    head->prev = node;
}
static void list_del(struct list_head *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
}
static void list_splice_init(struct list_head *head, struct list_head *target)
{
    while (head->next != head) {
        struct list_head *node = head->next;
        list_del(node);
        list_add_tail(node, target);
    }
}
#define list_for_each_entry_safe(pos, next_entry, head, member) \
    for (struct list_head *cursor = (head)->next; \
         cursor != (head) && ((pos) = (void *)((char *)cursor - offsetof(__typeof__(*(pos)), member)), \
             (next_entry) = (cursor->next == (head) ? NULL : \
                 (void *)((char *)cursor->next - offsetof(__typeof__(*(pos)), member))), true); \
         cursor = (next_entry) ? &(next_entry)->member : (head))

struct work_struct { bool pending; };
enum { PR_TYPE_APR, PR_TYPE_GPR };
struct packet_router;
typedef struct {
    struct packet_router *pr;
    int id;
    void *callback, *priv;
} gpr_port_t;
struct gpr_allocated_port { gpr_port_t service; struct list_head retire_node; };
struct apr_rx_buf { struct list_head node; int id; };
struct packet_router {
    struct list_head rx_list, retired_ports;
    struct work_struct rx_work;
    int rx_lock, svcs_lock, callback_lock;
    bool svcs_idr[4];
    int type, rxwq;
};
#define mutex_lock(lock) ((void)(lock))
#define mutex_unlock(lock) ((void)(lock))
#define spin_lock_irqsave(lock, flags) ((void)(lock), (flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(lock), (void)(flags))
#define idr_remove(rows, id) ((void)assert((*(rows))[id]), (*(rows))[id] = false)
#define kfree(pointer) free(pointer)
static void queue_work(int queue, struct work_struct *work) { (void)queue; work->pending = true; }
static void apr_do_rx_callback(struct packet_router *router, struct apr_rx_buf *buf)
{
    (void)router;
    (void)buf;
    assert(false);
}
static unsigned int delivered, closed, unknown;
static struct gpr_allocated_port *ports[4];
static struct gpr_allocated_port *close_during_dispatch;
static void gpr_free_port(gpr_port_t *port);
static void submit(struct packet_router *router, int id)
{
    struct apr_rx_buf *buf = calloc(1, sizeof(*buf));
    assert(buf);
    buf->id = id;
    list_add_tail(&buf->node, &router->rx_list);
    queue_work(router->rxwq, &router->rx_work);
}
static void gpr_do_rx_callback(struct packet_router *router, struct apr_rx_buf *buf)
{
    if (!router->svcs_idr[buf->id])
        ++unknown;
    else if (ports[buf->id]->service.callback)
        ++delivered;
    else
        ++closed;
    if (close_during_dispatch) {
        struct gpr_allocated_port *port = close_during_dispatch;
        close_during_dispatch = NULL;
        submit(router, port->service.id);
        gpr_free_port(&port->service);
    }
}

#include "router.inc"

static void register_port(struct packet_router *router, int id)
{
    ports[id] = calloc(1, sizeof(*ports[id]));
    assert(ports[id] && !router->svcs_idr[id]);
    ports[id]->service = (gpr_port_t){router, id, &delivered, &closed};
    router->svcs_idr[id] = true;
}
static void run_worker(struct packet_router *router)
{
    assert(router->rx_work.pending);
    router->rx_work.pending = false;
    apr_rxwq(&router->rx_work);
}
int main(void)
{
    struct packet_router router = {.type = PR_TYPE_GPR};
    list_init(&router.rx_list);
    list_init(&router.retired_ports);
    register_port(&router, 0);
    submit(&router, 0);
    run_worker(&router);
    assert(delivered == 1 && !unknown);

    submit(&router, 0);
    gpr_free_port(&ports[0]->service);
    assert(router.svcs_idr[0] && !ports[0]->service.callback && !ports[0]->service.priv);
    run_worker(&router);
    assert(closed == 1 && !unknown && !router.svcs_idr[0]);

    register_port(&router, 0);
    register_port(&router, 1);
    submit(&router, 0);
    close_during_dispatch = ports[1];
    run_worker(&router);
    assert(router.svcs_idr[1] && router.rx_work.pending);
    run_worker(&router);
    assert(delivered == 2 && closed == 2 && !unknown && !router.svcs_idr[1]);

    gpr_free_port(&ports[0]->service);
    run_worker(&router);
    assert(!router.svcs_idr[0] && !router.rx_work.pending);
    submit(&router, 3);
    run_worker(&router);
    assert(unknown == 1);
}
C
for test in transport router; do
    "${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all "$work/$test.c" -o "$work/$test"
    "$work/$test"
done
printf '%s\n' 'Seven WCN6750 reply cases, 34 SMMU match cases and five GPR queue cases passed.'
