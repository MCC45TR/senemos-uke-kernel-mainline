// SPDX-License-Identifier: MIT
#pragma once

// Same-kernel, little-endian Android and Fedora endpoints. Each authorized
// view gets a dedicated anonymous Unix seqpacket pair from the supervisor.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace uke::session::frames {
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);

struct Fd {
    int value;
    explicit Fd(int fd = -1) : value(fd) {}
    Fd(Fd&& other) noexcept : value(other.value) { other.value = -1; }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { reset(); }
    void reset(int fd = -1) {
        if (value >= 0) close(value);
        value = fd;
    }
};

enum class Kind : uint32_t { configure = 1, pixels, consumed };
struct Packet {
    uint32_t magic = 0x31464b55; // UKF1
    Kind kind = Kind::configure;
    uint64_t view = 0, revision = 0, serial = 0;
    uint32_t width = 0, height = 0, dpi = 0, milliHz = 0;

    bool valid() const {
        return magic == 0x31464b55 && view && revision &&
            width && height && width <= 8192 && height <= 8192 &&
            width * height <= 16777216 && dpi >= 72 && dpi <= 1280 &&
            milliHz >= 1000 && milliHz <= 500000 &&
            ((kind == Kind::configure && !serial) ||
             ((kind == Kind::pixels || kind == Kind::consumed) && serial));
    }
    bool sameRoute(const Packet& other) const {
        return view == other.view && revision == other.revision &&
               width == other.width && height == other.height &&
               dpi == other.dpi && milliHz == other.milliHz;
    }
    bool descriptor() const { return kind == Kind::pixels; }
    size_t bytes() const { return size_t(width) * height * 4; }
};
static_assert(sizeof(Packet) == 48);

inline bool endpoint(int fd) {
    int domain = 0, type = 0;
    socklen_t len = sizeof(int);
    return getsockopt(fd, SOL_SOCKET, SO_DOMAIN, &domain, &len) == 0 && domain == AF_UNIX &&
           getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &len) == 0 && type == SOCK_SEQPACKET;
}

template<class Record>
inline bool sendPacket(int fd, Record packet, int pixels = -1) {
    if (!packet.valid() || ((pixels >= 0) != packet.descriptor())) return false;
    iovec io{&packet, sizeof(packet)};
    msghdr msg{};
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
    if (pixels >= 0) {
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        auto* c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &pixels, sizeof(int));
    }
    ssize_t n;
    do { n = sendmsg(fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT); } while (n < 0 && errno == EINTR);
    return n == sizeof(packet);
}

// Close every installed descriptor even on a truncated or invalid record.
template<class Record>
inline bool receive(int fd, Record& packet, Fd& pixels) {
    pixels.reset();
    iovec io{&packet, sizeof(packet)};
    alignas(cmsghdr) char control[CMSG_SPACE(2 * sizeof(int))]{};
    msghdr msg{};
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    ssize_t n;
    do { n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC | MSG_DONTWAIT); } while (n < 0 && errno == EINTR);
    if (n < 0) return false;
    bool ok = n == sizeof(packet) && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC));
    for (auto* c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) {
            ok = false;
            continue;
        }
        const auto size = c->cmsg_len - CMSG_LEN(0);
        if (size != sizeof(int) || pixels.value >= 0) ok = false;
        for (size_t i = 0; i + sizeof(int) <= size; i += sizeof(int)) {
            int next;
            memcpy(&next, CMSG_DATA(c) + i, sizeof(next));
            pixels.reset(next);
        }
    }
    if (ok && packet.valid() && ((pixels.value >= 0) == packet.descriptor())) return true;
    pixels.reset();
    return false;
}

inline constexpr int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL;

inline bool immutable(int fd, size_t bytes) {
    struct stat st{};
    const int flags = fcntl(fd, F_GET_SEALS);
    return flags >= 0 && (flags & seals) == seals && fstat(fd, &st) == 0 &&
           S_ISREG(st.st_mode) && st.st_size == static_cast<off_t>(bytes);
}

// The caller owns the display and excludes secure layers before composition.
// Never include row padding or an alpha channel from the source in the file.
inline bool publish(int fd, Packet packet, const uint8_t* rgba, size_t size, size_t stride) {
    if (!rgba || !packet.valid() || packet.kind != Kind::pixels ||
        stride < packet.width * 4 || stride > 131072 ||
        size < uint64_t(packet.height - 1) * stride + packet.width * 4) return false;
    Fd buffer(memfd_create("uke-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (buffer.value < 0 || ftruncate(buffer.value, packet.bytes()) != 0) return false;
    auto* ptr = mmap(nullptr, packet.bytes(), PROT_READ | PROT_WRITE, MAP_SHARED, buffer.value, 0);
    if (ptr == MAP_FAILED) return false;
    auto* dst = static_cast<uint32_t*>(ptr);
    for (uint32_t y = 0; y < packet.height; ++y) {
        const uint8_t* row = rgba + y * stride;
        for (uint32_t x = 0; x < packet.width; ++x, row += 4) {
            *dst++ = row[3] ? 0xff000000u | (row[0] << 16) | (row[1] << 8) | row[2] : 0xff000000u;
        }
    }
    return munmap(ptr, packet.bytes()) == 0 &&
           fcntl(buffer.value, F_ADD_SEALS, seals) == 0 &&
           sendPacket(fd, packet, buffer.value);
}
} // namespace uke::session::frames
