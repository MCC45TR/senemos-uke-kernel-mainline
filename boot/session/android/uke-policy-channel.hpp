// SPDX-License-Identifier: MIT
#pragma once

#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

namespace uke::session::hosted::decision {
// Same kernel and byte order. One fixed request per init stage.
// No caller-supplied paths, domains, classes or permissions.
inline constexpr int slot = 52;
// Require a helper that also authorizes manager registration and lookup.
inline constexpr uint32_t checkBootstrap = 0x33444b55;
inline constexpr uint32_t checkSecond = 0x34444b55;
inline constexpr char issuer[] = "system_u:system_r:uke_android_query_t:s0";

struct Status {
    uint32_t version, sequence, enforcing, policyload, denyUnknown;
    bool operator==(const Status&) const = default;
};
struct Request {
    uint32_t operation;
    Status status;
    uint8_t nonce[16];
};
struct Reply {
    Request request;
    uint32_t avSequence;
    char apex[64], manager[64];
};
static_assert(sizeof(Request) == 40 && sizeof(Reply) == 172);

struct Offer {
    uint32_t operation = checkBootstrap;
    bool valid() const { return operation == checkBootstrap; }
    bool descriptor() const { return true; }
};

inline bool peer(int fd) {
    int kind{};
    socklen_t size = sizeof(kind);
    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &kind, &size) ||
        size != sizeof(kind) || kind != SOCK_SEQPACKET) return false;
    char label[128]{};
    size = sizeof(label);
    return !getsockopt(fd, SOL_SOCKET, SO_PEERSEC, label, &size) &&
           size == sizeof(issuer) && !memcmp(label, issuer, sizeof(issuer));
}

template<class Packet>
inline bool receive(int fd, Packet& packet, int timeout) {
    pollfd ready{fd, POLLIN, 0};
    iovec data{&packet, sizeof(packet)};
    msghdr msg{};
    msg.msg_iov = &data;
    msg.msg_iovlen = 1;
    return poll(&ready, 1, timeout) == 1 && (ready.revents & POLLIN) &&
           recvmsg(fd, &msg, MSG_DONTWAIT) == sizeof(packet) &&
           !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC));
}

inline bool snapshot(Status& status) {
    int fd = open("/sys/fs/selinux/status", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    auto n = read(fd, &status, sizeof(status));
    close(fd);
    return n == sizeof(status) && status.version == 1 &&
           !(status.sequence & 1) && status.enforcing == 1;
}

inline bool matches(const Request& check, const Reply& result, const char* apex, const char* manager) {
    return !memcmp(&check, &result.request, sizeof(check)) && result.avSequence &&
           !strncmp(apex, result.apex, sizeof(result.apex)) &&
           !strncmp(manager, result.manager, sizeof(result.manager));
}

inline bool request(uint32_t stage, const char* apex, const char* manager, Reply& result) {
    Request check{stage, {}, {}};
    Status after{};
    return peer(slot) && snapshot(check.status) &&
           getrandom(check.nonce, sizeof(check.nonce), 0) == sizeof(check.nonce) &&
           send(slot, &check, sizeof(check), MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(check) &&
           receive(slot, result, 5000) && matches(check, result, apex, manager) &&
           snapshot(after) && after == check.status;
}
} // namespace uke::session::hosted::decision
