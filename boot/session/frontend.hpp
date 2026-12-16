// SPDX-License-Identifier: MIT
#pragma once
#include "seat.hpp"
#include "supervisor.hpp"
#include <sys/un.h>

namespace uke::session {

// Sole owner of an authenticated session endpoint after the launcher execs.
// Descriptor validation checks the transport, not the identity of a profile.
inline bool privateChannel(int fd) {
    sockaddr_un address{};
    socklen_t size = sizeof(address);
    if (!frames::endpoint(fd) ||
        getsockname(fd, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
        size != offsetof(sockaddr_un, sun_path)) return false;
    size = sizeof(address);
    return getpeername(fd, reinterpret_cast<sockaddr*>(&address), &size) == 0 &&
           size == offsetof(sockaddr_un, sun_path) && fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
}

class Frontend final {
    Seat seat;
    Supervisor gui;
public:
    Frontend(QDBusConnection connection, frames::Fd channel, Supervisor::Mode mode,
             std::function<void()> ended)
        : seat(std::move(connection)), gui(std::move(channel), mode, std::move(ended)) {
        QObject::connect(&seat, &Seat::revoked, &gui, &Supervisor::revoke);
        if (!seat.acquire()) throw std::runtime_error("no active local Wayland session");
        gui.enableContacts();
    }
    void close() { gui.revoke(); }
    size_t count() const { return gui.count(); }
    bool bound(ViewId view) const { return gui.bound(view); }
};
} // namespace uke::session
