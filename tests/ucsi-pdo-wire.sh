#!/usr/bin/env bash
# Compile the actual UCSI source PDO reader with a synthetic PPM transport.
set -Eeuo pipefail
kernel=${1:?Pass prepared Linux source}
ucsi=$kernel/drivers/usb/typec/ucsi
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
{
    cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
enum typec_role { TYPEC_SINK, TYPEC_SOURCE };
#define BIT(n) (1U << (n))
#define PDO_MAX_OBJECTS 7
#define UCSI_CONSTAT(con, field) ((con)->status_##field)
#define dev_err(dev, ...) ((void)(dev))
struct ucsi {
    struct { unsigned int features; } cap;
    unsigned int quirks;
    void *dev;
};
struct ucsi_connector {
    struct ucsi *ucsi;
    unsigned int num, status_PWR_DIR;
    bool uke_pd_contract_enabled;
    u64 contract_status_ns, contract_status_seq, contract_pdos_ns, contract_pdos_seq;
    u32 src_pdos[PDO_MAX_OBJECTS];
    int num_pdos;
};
static bool is_source(enum typec_role role) { return role == TYPEC_SOURCE; }
static u64 ktime_get_boottime_ns(void) { return 200; }
static unsigned int calls, notifications;
static int lengths[2];
static const u32 incoming[PDO_MAX_OBJECTS] = { 10, 20, 30, 40, 50, 60, 70 };
static void ucsi_port_psy_changed(struct ucsi_connector *con)
{
    assert(con);
    notifications++;
}
C
    grep -E '^#define[[:space:]]+UCSI_(GET_PDOS([_A-Z]*\(|_SRC_PDOS[[:space:]]|[[:space:]])|CONNECTOR_NUMBER\(|COMMAND\(|MAX_PDOS[[:space:]]|CAP_PDO_DETAILS[[:space:]]|NO_PARTNER_PDOS[[:space:]])' "$ucsi/ucsi.h"
    cat <<'C'
static int ucsi_send_command(struct ucsi *ucsi, u64 request, void *reply, size_t size)
{
    assert(ucsi && calls <= 1);
    unsigned int offset = calls ? 4 : 0;
    unsigned int capacity = calls ? 3 : 4;
    assert(size == capacity * sizeof(u32));
    u64 expected = UCSI_COMMAND(UCSI_GET_PDOS) | UCSI_CONNECTOR_NUMBER(1) |
                   UCSI_GET_PDOS_PARTNER_PDO(1) | UCSI_GET_PDOS_PDO_OFFSET(offset) |
                   UCSI_GET_PDOS_NUM_PDOS(capacity - 1) | UCSI_GET_PDOS_SRC_PDOS;
    assert(request == expected);
    int length = lengths[calls++];
    if (length > 0) {
        size_t copied = (size_t)length < size ? (size_t)length : size;
        memcpy(reply, &incoming[offset], copied);
    }
    return length;
}
C
    for function in ucsi_read_pdos ucsi_get_pdos ucsi_get_src_pdos; do
        awk -v fn="$function" '$0 ~ "^static int " fn "\\(" {emit=1} emit {print} emit && /^}/ {exit}' "$ucsi/ucsi.c"
    done
    cat <<'C'
int main(void)
{
    struct ucsi transport = { .cap.features = UCSI_CAP_PDO_DETAILS };
    struct ucsi_connector original = {
        .ucsi = &transport, .num = 1, .uke_pd_contract_enabled = true,
        .contract_status_ns = 100, .contract_status_seq = 7, .contract_pdos_ns = 150,
        .contract_pdos_seq = 7, .num_pdos = 7,
        .src_pdos = { 100, 200, 300, 400, 500, 600, 700 }
    };
    const struct {
        int first, second, result;
        unsigned int transfers;
    } cases[] = {
        {5, 0, -EPROTO, 1}, {20, 0, -EPROTO, 1}, {3, 0, -EPROTO, 1},
        {16, 9, -EPROTO, 2}, {16, 16, -EPROTO, 2}, {16, -EIO, -EIO, 2},
        {-EIO, 0, -EIO, 1}, {0, 0, 0, 1}, {4, 0, 1, 1}, {12, 0, 3, 1},
        {16, 0, 4, 2}, {16, 4, 5, 2}, {16, 12, 7, 2},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct ucsi_connector con = original;
        calls = 0;
        notifications = 0;
        lengths[0] = cases[i].first;
        lengths[1] = cases[i].second;
        int result = ucsi_get_src_pdos(&con);
        assert(result == cases[i].result);
        assert(calls == cases[i].transfers);
        if (result < 0) {
            assert(con.contract_pdos_ns == 0);
            assert(con.num_pdos == original.num_pdos && notifications == 0);
            assert(memcmp(con.src_pdos, original.src_pdos, sizeof(con.src_pdos)) == 0);
        } else {
            assert(con.num_pdos == result && notifications == 1);
            assert(con.contract_pdos_ns == (result ? 200 : 0));
            assert(con.contract_pdos_seq == 7);
            for (int pos = 0; pos < PDO_MAX_OBJECTS; pos++)
                assert(con.src_pdos[pos] == (pos < result ? incoming[pos] : 0));
        }
    }
    puts("Actual source PDO parser validated 13 complete, malformed and failed replies");
}
C
} > "$work/test.c"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$work/test.c" -o "$work/test"
"$work/test"
