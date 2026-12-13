#!/usr/bin/env bash
# Exercise actual partner class registration with transient failures and an empty PDO reply.
set -Eeuo pipefail
kernel=${1:?Pass prepared Linux source}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
{
    cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define ERR_PTR(n) ((void *)(intptr_t)(n))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
enum typec_role { TYPEC_SINK, TYPEC_SOURCE };
enum phase { NONE, REGISTER_PD, GET_SOURCE, GET_SINK, LINK_PD };
struct usb_power_delivery_desc { unsigned int revision; };
struct usb_power_delivery { bool live; };
struct usb_power_delivery_capabilities { bool live; };
struct typec_partner { struct usb_power_delivery *linked; };
struct ucsi { struct { unsigned int pd_version; } cap; };
struct ucsi_connector {
    struct ucsi *ucsi;
    struct typec_partner *partner;
    struct usb_power_delivery *partner_pd;
    struct usb_power_delivery_capabilities *partner_source_caps, *partner_sink_caps;
};
static struct usb_power_delivery pd;
static struct usb_power_delivery_capabilities caps[2];
static enum phase fail_at;
static int failure;
static unsigned int empty_caps, calls;

static struct usb_power_delivery *typec_partner_usb_power_delivery_register(
        struct typec_partner *partner, struct usb_power_delivery_desc *desc)
{
    assert(partner && !partner->linked && desc->revision == 0x0300 && !pd.live);
    calls++;
    if (fail_at == REGISTER_PD)
        return ERR_PTR(failure);
    pd.live = true;
    return &pd;
}

static struct usb_power_delivery_capabilities *ucsi_get_pd_caps(
        struct ucsi_connector *con, enum typec_role role, bool partner)
{
    assert(con->partner_pd == &pd && pd.live && partner && !caps[role].live);
    calls++;
    if (fail_at == (role == TYPEC_SOURCE ? GET_SOURCE : GET_SINK))
        return ERR_PTR(failure);
    if (empty_caps & (1U << role))
        return NULL;
    caps[role].live = true;
    return &caps[role];
}

static void usb_power_delivery_unregister_capabilities(struct usb_power_delivery_capabilities *cap)
{
    if (!cap)
        return;
    assert(pd.live && cap->live);
    cap->live = false;
}

static void usb_power_delivery_unregister(struct usb_power_delivery *value)
{
    if (!value)
        return;
    assert(value == &pd && pd.live && !caps[0].live && !caps[1].live);
    pd.live = false;
}

static int typec_partner_set_usb_power_delivery(struct typec_partner *partner,
                                                struct usb_power_delivery *value)
{
    if (value) {
        assert(!partner->linked && value == &pd && value->live);
        calls++;
        if (fail_at == LINK_PD)
            return failure;
    }
    partner->linked = value;
    return 0;
}
C
    awk '
        /^static (int ucsi_register_partner_pdos|void ucsi_unregister_partner_pdos)\(/ { emit=1 }
        emit { print }
        emit && /^}/ { emit=0; count++ }
        END { exit count != 2 }
    ' "$kernel/drivers/usb/typec/ucsi/ucsi.c"
    cat <<'C'
static void check_empty(struct ucsi_connector *con)
{
    assert(!con->partner_pd && !con->partner_source_caps && !con->partner_sink_caps);
    assert(!con->partner->linked && !pd.live && !caps[0].live && !caps[1].live);
}

int main(void)
{
    struct ucsi transport = { .cap.pd_version = 0x0300 };
    struct typec_partner partner = { 0 };
    struct ucsi_connector con = { .ucsi = &transport, .partner = &partner };
    const enum phase stages[] = { GET_SINK, GET_SOURCE, REGISTER_PD, LINK_PD };
    const int errors[] = { -ETIMEDOUT, -EBUSY, -EPROTO };

    for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); i++) {
        for (size_t j = 0; j < sizeof(errors) / sizeof(errors[0]); j++) {
            fail_at = stages[i];
            failure = errors[j];
            assert(ucsi_register_partner_pdos(&con) == failure);
            check_empty(&con);
            fail_at = NONE;
            calls = 0;
            assert(ucsi_register_partner_pdos(&con) == 0 && calls == 4);
            assert(con.partner_pd == &pd && partner.linked == &pd);
            assert(ucsi_register_partner_pdos(&con) == 0 && calls == 4);
            assert(typec_partner_set_usb_power_delivery(&partner, NULL) == 0);
            ucsi_unregister_partner_pdos(&con);
            check_empty(&con);
        }
    }
    for (empty_caps = 1; empty_caps < 4; empty_caps++) {
        assert(ucsi_register_partner_pdos(&con) == 0 && partner.linked == &pd);
        assert(!!con.partner_source_caps == !(empty_caps & (1U << TYPEC_SOURCE)));
        assert(!!con.partner_sink_caps == !(empty_caps & (1U << TYPEC_SINK)));
        assert(typec_partner_set_usb_power_delivery(&partner, NULL) == 0);
        ucsi_unregister_partner_pdos(&con);
        ucsi_unregister_partner_pdos(&con);
        check_empty(&con);
    }
    puts("UCSI partner PD registration: 12 partial cleanup/retry and three empty-capability cases passed.");
}
C
} > "$work/test.c"
sanitize=()
[[ -z ${UKE_UCSI_SANITIZE:-} ]] || sanitize=(-fsanitize=address,undefined -fno-omit-frame-pointer)
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "${sanitize[@]}" "$work/test.c" -o "$work/test"
"$work/test"
