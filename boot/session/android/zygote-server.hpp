// SPDX-License-Identifier: MIT
#pragma once

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/pidfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace uke::session {

// Parent side of nativeForkSystemServer only. Never block Android startup,
// keep an FD in the Zygote, or send a numeric PID across namespaces.
inline bool reportSystemServer(pid_t child) {
    if (child <= 1 || getuid() || geteuid() || getgid() || getegid()) return false;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    constexpr char path[] = "/dev/uke-host/zygote";
    static_assert(sizeof(path) <= sizeof(address.sun_path));
    memcpy(address.sun_path, path, sizeof(path));
    const int saved = errno;
    const int channel = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    bool sent = false;
    if (channel >= 0) {
        ucred peer{};
        socklen_t size = sizeof(peer);
        if (!connect(channel, reinterpret_cast<sockaddr*>(&address), sizeof(address)) &&
                !getsockopt(channel, SOL_SOCKET, SO_PEERCRED, &peer, &size) &&
                size == sizeof(peer) && !peer.pid && !peer.uid && !peer.gid) {
            const int pin = pidfd_open(child, 0);
            if (pin >= 0) {
                uint32_t magic = 0x315a4b55; // UKZ1
                iovec data{&magic, sizeof(magic)};
                alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
                msghdr message{};
                message.msg_iov = &data;
                message.msg_iovlen = 1;
                message.msg_control = control;
                message.msg_controllen = sizeof(control);
                auto* header = CMSG_FIRSTHDR(&message);
                header->cmsg_level = SOL_SOCKET;
                header->cmsg_type = SCM_RIGHTS;
                header->cmsg_len = CMSG_LEN(sizeof(pin));
                memcpy(CMSG_DATA(header), &pin, sizeof(pin));
                sent = sendmsg(channel, &message, MSG_DONTWAIT | MSG_NOSIGNAL) == sizeof(magic);
                close(pin);
            }
        }
        close(channel);
    }
    errno = saved;
    return sent;
}

} // namespace uke::session
