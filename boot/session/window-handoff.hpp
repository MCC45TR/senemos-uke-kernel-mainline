// SPDX-License-Identifier: MIT
#pragma once

#include "launcher.hpp"
#include "window-decisions.hpp"
#include <QFile>
#include <QRandomGenerator>
#include <QSocketNotifier>
#include <QTemporaryDir>
#include <functional>
#include <optional>
#include <utility>
#include <poll.h>
#include <sys/un.h>

namespace uke::session {

struct WindowTicket {
    uint32_t magic = 0x33574b55; // UKW3
    int32_t androidUser = -1;
    uint64_t serial = 0;
    bool valid() const { return magic == 0x33574b55 && androidUser >= 0 && serial; }
    bool descriptor() const { return true; }
};
static_assert(sizeof(WindowTicket) == 16);

// One private notification inode per hosted ROM. Bind only this file
// read-only into the guest. CLOSE_WRITE wakes an idle system_server.
class WindowSignal final {
    QTemporaryDir directory;
    dev_t device{};
    ino_t inode{};
public:
    WindowSignal() : directory(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/uke-request-XXXXXX") {
        struct stat st{};
        if (!getuid() || getuid() != geteuid() || getgid() != getegid() ||
                !directory.isValid() || !directory.path().startsWith('/') ||
                lstat(QFile::encodeName(directory.path()).constData(), &st) ||
                !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 0777) != 0700)
            throw std::runtime_error("no private window request directory");
        frames::Fd file(open(QFile::encodeName(path()).constData(),
                             O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600));
        if (file.value < 0 || fchmod(file.value, 0644) || fstat(file.value, &st))
            throw std::runtime_error("cannot prepare window signal");
        device = st.st_dev;
        inode = st.st_ino;
    }
    QString path() const { return directory.filePath("request"); }

    bool publish(const WindowTicket& ticket) const {
        if (!ticket.valid()) return false;
        frames::Fd file(open(QFile::encodeName(path()).constData(),
                             O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
        struct stat st{};
        if (file.value < 0 || fstat(file.value, &st) || st.st_dev != device || st.st_ino != inode ||
                st.st_nlink != 1 || st.st_uid != getuid() || (st.st_mode & 07777) != 0644 ||
                !S_ISREG(st.st_mode) || ftruncate(file.value, 0)) return false;
        return write(file.value, &ticket, sizeof(ticket)) == sizeof(ticket);
    }
};

// Mount only the socket into the selected guest. The owner must obtain
// the system_server pidfd and mapped UID independently of this socket.
class WindowHandoff final {
    QTemporaryDir directory;
    frames::Fd listener;

    static bool matches(int connection, uid_t uid, int pinned) {
        ucred peer{};
        socklen_t size = sizeof(peer);
        if (!uid || uid == uid_t(-1) || uid == 65534 || pinned < 0 ||
                getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &size) ||
                size != sizeof(peer) || peer.uid != uid || peer.pid <= 0) return false;
        int fd = -1;
        size = sizeof(fd);
        if (getsockopt(connection, SOL_SOCKET, SO_PEERPIDFD, &fd, &size)) return false;
        frames::Fd actual(fd);
        // Compare the kernel process identities, never a recyclable PID.
        struct stat a{}, b{};
        pollfd state{pinned, POLLIN, 0};
        return size == sizeof(fd) && !fstat(fd, &a) && !fstat(pinned, &b) &&
               a.st_dev == b.st_dev && a.st_ino == b.st_ino && poll(&state, 1, 0) == 0;
    }

public:
    WindowHandoff() : directory(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/uke-XXXXXX"),
            listener(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) {
        struct stat parent{};
        if (listener.value < 0 || !getuid() || getuid() != geteuid() || getgid() != getegid() ||
                !directory.isValid() || !directory.path().startsWith('/') ||
                lstat(QFile::encodeName(directory.path()).constData(), &parent) ||
                !S_ISDIR(parent.st_mode) || parent.st_uid != getuid() || (parent.st_mode & 0777) != 0700)
            throw std::runtime_error("no private window handoff directory");
        const auto name = QFile::encodeName(path());
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (size_t(name.size()) >= sizeof(address.sun_path))
            throw std::runtime_error("window socket path too long");
        memcpy(address.sun_path, name.constData(), name.size() + 1);
        // The mapped system UID can connect through the guest-only mount.
        // The 0700 host directory is never mounted or shared.
        if (bind(listener.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ||
                chmod(address.sun_path, 0622) || listen(listener.value, 1))
            throw std::runtime_error("cannot prepare window handoff");
    }

    QString path() const { return directory.filePath("windows"); }
    int descriptor() const { return listener.value; }

    // Call once on readability, after authorization. Failure burns the
    // rendezvous as well. Never retry a transfer to a different process.
    bool deliver(Launcher& launcher, uid_t systemUid, int serverPidfd, const WindowTicket& ticket,
                 WindowDecisions& decisions) {
        if (listener.value < 0) return false;
        frames::Fd connection(accept4(listener.value, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        listener.reset();
        if (!QFile::remove(path()) || connection.value < 0 || !ticket.valid() ||
                !matches(connection.value, systemUid, serverPidfd)) return false;
        auto endpoint = launcher.start(Launcher::Mode::windows);
        if (decisions.attach(connection.value) && frames::sendPacket(connection.value, ticket, endpoint.value))
            return true;
        decisions.stop();
        launcher.stop();
        return false;
    }
};

// Keep login1 events flowing while the selected Android worker comes up.
// The listener and its pin are retired before reporting the result.
class WindowLaunch final : public QObject {
    Seat seat{QDBusConnection::connectToBus(
            "unix:path=/run/dbus/system_bus_socket", "uke-session-handoff")};
    Launcher launcher;
    WindowDecisions decisions{[this] { stop(); }};
    std::optional<WindowHandoff> handoff{std::in_place};
    frames::Fd pinned;
    WindowTicket ticket;
    uid_t uid = 0;
    QSocketNotifier input{QSocketNotifier::Read};
    QTimer deadline;
    std::function<void(bool)> completed;

    void finish(bool readable) {
        input.setEnabled(false);
        deadline.stop();
        bool sent = false;
        if (readable && handoff && completed) {
            try { sent = handoff->deliver(launcher, uid, pinned.value, ticket, decisions); }
            catch (const std::exception&) { sent = false; }
        }
        if (!sent) {
            decisions.stop();
            launcher.stop();
        }
        pinned.reset();
        handoff.reset();
        auto notify = std::exchange(completed, {});
        if (notify) notify(sent);
    }

public:
    WindowLaunch() {
        deadline.setSingleShot(true);
        connect(&input, &QSocketNotifier::activated, this, [this] {
            if (completed) finish(true);
        });
        connect(&deadline, &QTimer::timeout, this, &WindowLaunch::stop);
        connect(&seat, &Seat::revoked, this, &WindowLaunch::stop);
    }

    QString path() const { return handoff ? handoff->path() : QString{}; }

    // Call on the login owner's GUI thread. False means no callback was
    // registered. The caller can close its pidfd immediately on return.
    bool arm(uid_t systemUid, int serverPidfd, const WindowSignal& signal, int32_t androidUser,
             std::function<void(bool)> result) {
        if (!handoff || completed || !result || !QCoreApplication::instance() ||
                QThread::currentThread() != QCoreApplication::instance()->thread() ||
                thread() != QThread::currentThread()) return false;
        pinned.reset(fcntl(serverPidfd, F_DUPFD_CLOEXEC, 3));
        if (pinned.value < 0 || !seat.acquire() || !handoff) {
            stop();
            return false;
        }
        uid = systemUid;
        ticket.androidUser = androidUser;
        ticket.serial = QRandomGenerator::system()->generate64();
        if (!signal.publish(ticket)) {
            stop();
            return false;
        }
        completed = std::move(result);
        input.setSocket(handoff->descriptor());
        input.setEnabled(true);
        deadline.start(15000);
        return true;
    }

    bool running() const { return launcher.running(); }
    void stop() { finish(false); }
};
} // namespace uke::session
