// SPDX-License-Identifier: MIT
// Run as a standalone test on the host and with the Android ARM64 C library.
#include "../../boot/session/frames.hpp"
#include "../../boot/session/contacts.hpp"
#include "../../boot/session/control.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <poll.h>

using namespace uke::session::frames;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "frame test line %d errno %d\n", __LINE__, errno); return 1; } } while (0)

static int peer(int fd, int rounds) {
    CHECK(fd >= 3 && endpoint(fd) && rounds > 0 && rounds <= 10);
    Fd socket(fd), none;
    Packet route, p;
    for (int serial = 1; serial <= rounds; ++serial) {
        pollfd wait{fd, POLLIN, 0};
        CHECK(poll(&wait, 1, 5000) == 1 && receive(fd, p, none));
        CHECK(p.kind == Kind::configure && (!route.view || p.view == route.view) &&
              p.revision > route.revision);
        route = p;
        p.kind = Kind::pixels;
        p.serial = serial;
        const size_t stride = p.width * 4 + 16;
        auto* rgba = static_cast<uint8_t*>(malloc(stride * p.height));
        CHECK(rgba);
        memset(rgba, 0xa6, stride * p.height);
        for (uint32_t y = 0; y < p.height; ++y) {
            for (uint32_t x = 0; x < p.width; ++x) {
                auto* at = rgba + y * stride + x * 4;
                at[0] = x;
                at[1] = y;
                at[2] = 0x47;
                at[3] = x ? 255 : 0;
            }
        }
        CHECK(publish(fd, p, rgba, stride * p.height - 16, stride));
        free(rgba);
        CHECK(poll(&wait, 1, 5000) == 1 && receive(fd, p, none));
        CHECK(p.sameRoute(route) && p.kind == Kind::consumed && p.serial == uint64_t(serial));
    }
    printf("ACK %d\n", rounds);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3) return peer(atoi(argv[1]), atoi(argv[2]));
    CHECK(argc == 1);
    using namespace uke::session::control;
    CHECK(message(Action::windows).valid() && message(Action::outputs).valid());
    CHECK(message(Action::mappedOutputs).valid() && !message(Action::mappedOutputs, 1).valid());
    const Action roles[] = {Action::primaryOffer, Action::secondaryOffer};
    for (auto role : roles) {
        CHECK(message(role, 1).valid() && message(role, 1).descriptor());
        CHECK(!message(role).valid() && !message(role, 1, 2).valid());
        CHECK(!message(role, 1, 0, 3).valid());
    }
    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0);
    Fd host(pair[0]), guest(pair[1]), pixels;
    CHECK(endpoint(host.value) && endpoint(guest.value));
    namespace touch = uke::session::contacts;
    touch::Packet contact, received;
    contact.view = contact.revision = contact.serial = 1;
    contact.sample.tool = touch::finger;
    contact.sample.count = 2;
    contact.sample.points[0] = {37, touch::down, 0, 0, 1000};
    contact.sample.points[1] = {24, touch::move, 10, 8, 500};
    CHECK(sendPacket(host.value, contact));
    CHECK(receive(guest.value, received, pixels) && received.sample.points[1].id == 24);
    for (int i = 0; i < 11; ++i) {
        auto bad = contact;
        if (i == 0) bad.sample.count = 17;
        if (i == 1) bad.sample.points[1].id = 37;
        if (i == 2) bad.sample.points[0].pressure = 1001;
        if (i == 3) bad.sample.points[0].x = -1;
        if (i == 4) bad.sample.points[0].phase = 0;
        if (i == 5) bad.sample.tool = touch::pen;
        if (i == 6) bad.sample.tiltX = 1;
        if (i == 7) bad.sample.points[2].y = 1;
        if (i == 8) bad.reserved = 1;
        if (i == 9) bad.serial = 0;
        if (i == 10) bad.sample.tool = 99;
        CHECK(!sendPacket(host.value, bad));
    }
    Packet config, p;
    config.view = 1;
    config.revision = 1;
    config.width = 3;
    config.height = 2;
    config.dpi = 320;
    config.milliHz = 120000;
    CHECK(sendPacket(host.value, config));
    CHECK(receive(guest.value, p, pixels) && p.sameRoute(config) && pixels.value == -1);
    p.kind = Kind::pixels;
    p.serial = 1;
    const uint8_t input[] = {10, 20, 30, 255, 40, 50, 60, 0, 70, 80, 90, 255,
                             0xaa, 0xbb, 0xcc, 0xdd,
                             1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255};
    const uint32_t expected[] = {0xff0a141e, 0xff000000, 0xff46505a,
                                 0xff010203, 0xff040506, 0xff070809};
    CHECK(!publish(guest.value, p, input, sizeof(input) - 1, 16));
    CHECK(!publish(guest.value, p, input, sizeof(input), 11));
    CHECK(publish(guest.value, p, input, sizeof(input), 16));
    CHECK(receive(host.value, p, pixels) && p.sameRoute(config) && p.kind == Kind::pixels);
    CHECK(immutable(pixels.value, sizeof(expected)));
    uint32_t actual[6]{};
    CHECK(pread(pixels.value, actual, sizeof(actual), 0) == sizeof(actual));
    CHECK(!memcmp(expected, actual, sizeof(expected)));
    CHECK(pwrite(pixels.value, actual, sizeof(actual), 0) == -1);
    p.kind = Kind::consumed;
    CHECK(sendPacket(host.value, p));
    CHECK(receive(guest.value, p, pixels) && p.kind == Kind::consumed && p.serial == 1);
    CHECK(pixels.value == -1);
    // Check both duplicate and truncated SCM_RIGHTS sets. The receiver
    // owns every installed descriptor even when it rejects the packet.
    for (int count = 2; count <= 5; count += 3) {
        int aliases[5];
        for (auto& fd : aliases) fd = host.value;
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(aliases))]{};
        p.kind = Kind::pixels;
        iovec body{&p, sizeof(p)};
        msghdr msg{};
        msg.msg_iov = &body;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = CMSG_SPACE(count * sizeof(int));
        auto* c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(count * sizeof(int));
        memcpy(CMSG_DATA(c), aliases, count * sizeof(int));
        int available = dup(host.value);
        CHECK(available >= 0);
        close(available);
        CHECK(sendmsg(host.value, &msg, MSG_NOSIGNAL) == sizeof(p));
        CHECK(!receive(guest.value, p, pixels) && pixels.value == -1);
        int next = dup(host.value);
        CHECK(next == available);
        close(next);
    }
    config.width = 8192;
    config.height = 8192;
    CHECK(!sendPacket(host.value, config));
    host.reset();
    CHECK(!receive(guest.value, p, pixels));
    puts("PASS native frame packet and immutable pixel round trip");
    return 0;
}
