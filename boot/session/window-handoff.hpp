// SPDX-License-Identifier: MIT
#pragma once

#include "launcher.hpp"
#include "window-decisions.hpp"
#include <QFile>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QTemporaryDir>
#include <functional>
#include <optional>
#include <utility>
#include <poll.h>
#include <sys/pidfd.h>
#include <sys/un.h>

namespace uke::session {

struct WindowTicket {
    uint32_t magic = 0x34574b55; // UKW4
    int32_t androidUser = -1;
    uint64_t serial = 0;
    bool valid() const { return magic == 0x34574b55 && androidUser >= 0 && serial; }
    bool descriptor() const { return true; }
};
static_assert(sizeof(WindowTicket) == 16);

// Host IDs from the supervisor's namespace mapping for AID_SYSTEM.
// A pidfd alone does not establish which Android identity the process uses.
struct MappedSystem {
    uid_t uid;
    gid_t gid;

    bool valid() const {
        return uid && gid && uid != 65534 && gid != 65534 &&
               uid != uid_t(-1) && gid != gid_t(-1);
    }

    bool matches(int fd, pidfd_info* identity = nullptr) const {
        constexpr auto fields = PIDFD_INFO_PID | PIDFD_INFO_CREDS;
        pidfd_info info{};
        info.mask = fields;
        pollfd state{fd, POLLIN, 0};
        const bool ok = valid() && fd >= 0 && !ioctl(fd, PIDFD_GET_INFO, &info) &&
               (info.mask & fields) == fields && info.pid && info.pid == info.tgid &&
               info.ruid == uid && info.euid == uid && info.suid == uid && info.fsuid == uid &&
               info.rgid == gid && info.egid == gid && info.sgid == gid && info.fsgid == gid &&
               poll(&state, 1, 0) == 0;
        if (ok && identity) *identity = info;
        return ok;
    }

    bool peerMatches(int connection, int pinned) const {
        ucred peer{};
        socklen_t size = sizeof(peer);
        if (!matches(pinned) ||
                getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &size) ||
                size != sizeof(peer) || peer.uid != uid || peer.gid != gid || peer.pid <= 0) return false;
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
};

// One private notification inode per hosted ROM. Bind only this file
// read-only into the guest. CLOSE_WRITE wakes an idle system_server.
class WindowSignal final : public QObject {
    const QString rom;
    const MappedSystem system;
    frames::Fd server;
    frames::Fd registration, readiness, windows, init;
    QSocketNotifier boot{QSocketNotifier::Read}, died{QSocketNotifier::Read};
    QTimer timeout;
    std::function<void(bool)> bootResult;
    bool hosted = false;
    QPointer<QObject> owner;
    QTemporaryDir directory;
    dev_t device{};
    ino_t inode{};
public:
    WindowSignal(QString romId, MappedSystem mapping) : rom(std::move(romId)), system(mapping),
            directory(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/uke-request-XXXXXX") {
        static const QRegularExpression id(QStringLiteral(R"(\A[A-Za-z0-9][A-Za-z0-9_.-]{0,63}\z)"));
        if (!system.valid() || !id.match(rom).hasMatch())
            throw std::invalid_argument("invalid hosted ROM identity");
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
        timeout.setSingleShot(true);
        timeout.setTimerType(Qt::PreciseTimer);
        connect(&boot, &QSocketNotifier::activated, this, [this] { finishBoot(true); });
        connect(&died, &QSocketNotifier::activated, this, [this] { finishBoot(false); });
        connect(&timeout, &QTimer::timeout, this, [this] { finishBoot(false); });
    }
    QString path() const { return directory.filePath("request"); }

    // Mount the individual sockets, never the private directory.
    QString prepareZygote() {
        if (thread() != QThread::currentThread() || hosted || owner || server.value >= 0 ||
                system.uid == getuid() || system.gid == getgid()) return {};
        hosted = true;
        const auto path = directory.filePath("zygote");
        if (!listenAt(path, 0600, registration) ||
                !listenAt(directory.filePath("ready"), 0622, readiness) ||
                !listenAt(directory.filePath("windows"), 0622, windows)) {
            registration.reset();
            readiness.reset();
            return {};
        }
        return path;
    }

    QString readyPath() const {
        return readiness.value >= 0 ? directory.filePath("ready") : QString{};
    }

    // One asynchronous boot attempt. No polling or watches on guest files.
    bool waitForBoot(int initPidfd, std::function<void(bool)> result, int timeoutMs = 180000) {
        if (thread() != QThread::currentThread() || readiness.value < 0 ||
                bootResult || !result || timeoutMs <= 0) return false;
        init.reset(fcntl(initPidfd, F_DUPFD_CLOEXEC, 3));
        if (!MappedSystem{getuid(), getgid()}.matches(init.value)) {
            init.reset();
            return false;
        }
        bootResult = std::move(result);
        boot.setSocket(readiness.value);
        died.setSocket(init.value);
        boot.setEnabled(true);
        died.setEnabled(true);
        timeout.start(timeoutMs);
        return true;
    }

private:
    static bool listenAt(const QString& path, mode_t mode, frames::Fd& out) {
        const auto name = QFile::encodeName(path);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (size_t(name.size()) >= sizeof(address.sun_path)) return false;
        memcpy(address.sun_path, name.constData(), name.size() + 1);
        frames::Fd listener(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        if (listener.value < 0 ||
                bind(listener.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ||
                chmod(address.sun_path, mode) || listen(listener.value, 1)) return false;
        out.reset(std::exchange(listener.value, -1));
        return true;
    }

    void finishBoot(bool connected) {
        if (!bootResult) return;
        boot.setEnabled(false);
        died.setEnabled(false);
        const bool timely = connected && timeout.remainingTime() > 0;
        timeout.stop();
        const bool removedReady = QFile::remove(readyPath());
        const bool removedZygote = QFile::remove(directory.filePath("zygote"));
        const bool ok = timely && removedReady && removedZygote && pinFromZygote(init.value);
        readiness.reset();
        registration.reset();
        if (!ok) windows.reset();
        init.reset();
        auto report = std::exchange(bootResult, {});
        report(ok);
    }

    // Neither the window connection nor a guest PID is an identity source.
    bool pinFromZygote(int initPidfd) {
        frames::Fd ready(accept4(readiness.value, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        frames::Fd channel(accept4(registration.value, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (ready.value < 0 || channel.value < 0) return false;
        const MappedSystem root{getuid(), getgid()};
        ucred peer{};
        socklen_t size = sizeof(peer);
        if (getsockopt(channel.value, SOL_SOCKET, SO_PEERCRED, &peer, &size) ||
                size != sizeof(peer) || peer.uid != root.uid || peer.gid != root.gid ||
                peer.pid <= 0) return false;
        int fd = -1;
        size = sizeof(fd);
        if (getsockopt(channel.value, SOL_SOCKET, SO_PEERPIDFD, &fd, &size)) return false;
        frames::Fd parent(fd), child;
        struct Record {
            uint32_t magic;
            bool valid() const { return magic == 0x315a4b55; } // UKZ1
            bool descriptor() const { return true; }
        } record{};
        pidfd_info init{}, zygote{}, target{};
        if (size != sizeof(fd) || !frames::receive(channel.value, record, child) ||
                !root.matches(initPidfd, &init) || !root.matches(parent.value, &zygote) ||
                !system.matches(child.value, &target) || zygote.pid != uint32_t(peer.pid) ||
                zygote.ppid != init.pid || target.ppid != zygote.pid ||
                !system.peerMatches(ready.value, child.value)) return false;
        pollfd live[]{{initPidfd, POLLIN, 0}, {parent.value, POLLIN, 0}, {child.value, POLLIN, 0}};
        if (poll(live, 3, 0) != 0) return false;
        server.reset(std::exchange(child.value, -1));
        return true;
    }

public:
    // Called once by the trusted supervisor, independently of the peer.
    // A restarted Android runtime must use a fresh mount and identity.
    bool pinServer(int pidfd) {
        if (thread() != QThread::currentThread() || hosted || server.value >= 0) return false;
        frames::Fd pin(fcntl(pidfd, F_DUPFD_CLOEXEC, 3));
        if (!system.matches(pin.value)) return false;
        server.reset(std::exchange(pin.value, -1));
        return true;
    }

private:
    friend class WindowLaunch;
    friend class WindowHandoff;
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

// Each attempt consumes one connection. Only the listening socket
// survives between launches of the same first-stage hosted runtime.
class WindowHandoff final {
    std::optional<QTemporaryDir> directory;
    QString name;
    frames::Fd listener, accepted;

public:
    explicit WindowHandoff(WindowSignal* signal = nullptr) {
        if (signal && signal->hosted) {
            if (!signal->system.matches(signal->server.value)) return;
            listener.reset(fcntl(signal->windows.value, F_DUPFD_CLOEXEC, 3));
            if (listener.value >= 0) name = signal->directory.filePath("windows");
            return;
        }
        // Independent runtimes with a supervisor-provided process pin.
        directory.emplace(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/uke-XXXXXX");
        struct stat parent{};
        if (!getuid() || getuid() != geteuid() || getgid() != getegid() ||
                !directory->isValid() || !directory->path().startsWith('/') ||
                lstat(QFile::encodeName(directory->path()).constData(), &parent) ||
                !S_ISDIR(parent.st_mode) || parent.st_uid != getuid() || (parent.st_mode & 0777) != 0700)
            throw std::runtime_error("no private window handoff directory");
        name = directory->filePath("windows");
        if (!WindowSignal::listenAt(name, 0622, listener))
            throw std::runtime_error("cannot prepare window handoff");
    }

    QString path() const { return name; }
    int descriptor() const { return listener.value; }
    int peer() const { return accepted.value; }
    bool acceptPeer(const WindowSignal& source) {
        return acceptPeer(source.system, source.server.value);
    }
    frames::Fd takePeer(const WindowSignal& source, const WindowTicket& ticket) {
        return takePeer(source.system, source.server.value, ticket);
    }

    bool acceptPeer(MappedSystem system, int serverPidfd) {
        if (listener.value < 0) return false;
        frames::Fd connection(accept4(listener.value, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        listener.reset();
        if ((directory && !QFile::remove(name)) || connection.value < 0 ||
                !system.peerMatches(connection.value, serverPidfd)) return false;
        accepted.reset(std::exchange(connection.value, -1));
        return true;
    }

    // Require the current ticket before transferring any descriptor.
    // A delayed connection from an expired request can never claim it.
    frames::Fd takePeer(MappedSystem system, int serverPidfd, const WindowTicket& ticket) {
        frames::Fd connection(std::exchange(accepted.value, -1)), extra;
        struct Request : WindowTicket {
            bool descriptor() const { return false; }
        } request{};
        static_assert(sizeof(Request) == sizeof(WindowTicket));
        if (!ticket.valid() || !system.peerMatches(connection.value, serverPidfd) ||
                !frames::receive(connection.value, request, extra) ||
                request.androidUser != ticket.androidUser || request.serial != ticket.serial)
            return frames::Fd{};
        return connection;
    }

    // Call once on readability, after authorization. Failure burns the
    // rendezvous as well. Never retry a transfer to a different process.
    bool deliver(Launcher& launcher, const WindowSignal& source, const WindowTicket& ticket,
                 WindowDecisions& decisions) {
        auto connection = takePeer(source, ticket);
        if (connection.value < 0) return false;
        auto endpoint = launcher.start(Launcher::Mode::windows);
        if (decisions.attach(connection.value) && frames::sendPacket(connection.value, ticket, endpoint.value))
            return true;
        decisions.stop();
        launcher.stop();
        return false;
    }
};

// Keep login1 events flowing while the selected Android worker comes up.
// One lease per ROM, from socket setup through presentation teardown.
class WindowLaunch final : public QObject {
    Seat seat{QDBusConnection::connectToBus(
            "unix:path=/run/dbus/system_bus_socket", "uke-session-handoff")};
    Launcher launcher;
    WindowDecisions decisions{[this] { stop(); }};
    QPointer<WindowSignal> source;
    std::optional<WindowHandoff> handoff;
    frames::Fd pinned;
    WindowTicket ticket;
    QSocketNotifier input{QSocketNotifier::Read};
    QSocketNotifier exited{QSocketNotifier::Read};
    QMessageBox* prompt = nullptr;
    QTimer deadline;
    std::function<void(bool)> completed;

    void dismiss() {
        if (!prompt) return;
        prompt->disconnect(this);
        prompt->hide();
        prompt->deleteLater();
        prompt = nullptr;
    }

    bool ready() const {
        if (!handoff || handoff->descriptor() < 0 || !source ||
                !source->system.matches(pinned.value)) return false;
        pollfd watch{handoff->descriptor(), POLLIN, 0};
        const int events = poll(&watch, 1, 0);
        if (events > 0) {
            frames::Fd stale(accept4(watch.fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        }
        return events == 0;
    }

    void approve() {
        dismiss();
        if (!seat.current() || !ready() || deadline.remainingTime() <= 0)
            return stop();
        ticket.serial = QRandomGenerator::system()->generate64();
        if (!source->publish(ticket)) return stop();
        input.setSocket(handoff->descriptor());
        input.setEnabled(true);
        deadline.start(15000);
    }

    void finish(bool readable) {
        input.setEnabled(false);
        dismiss();
        const bool timely = readable && handoff && completed && source && seat.current() &&
                            deadline.remainingTime() > 0;
        deadline.stop();
        bool sent = false;
        if (timely) {
            try { sent = handoff->deliver(launcher, *source, ticket, decisions); }
            catch (const std::exception&) { sent = false; }
        }
        if (!sent) {
            exited.setEnabled(false);
            pinned.reset();
            decisions.stop();
            launcher.stop();
            if (source) source->owner.clear();
            source.clear();
        }
        handoff.reset();
        auto notify = std::exchange(completed, {});
        if (notify) notify(sent);
    }

public:
    explicit WindowLaunch(WindowSignal& signal) {
        if (signal.thread() != thread() || signal.owner) return;
        handoff.emplace(&signal);
        if (handoff->descriptor() < 0) {
            handoff.reset();
            return;
        }
        source = &signal;
        signal.owner = this;
        connect(&signal, &QObject::destroyed, this, &WindowLaunch::stop);
        deadline.setSingleShot(true);
        deadline.setTimerType(Qt::PreciseTimer);
        connect(&input, &QSocketNotifier::activated, this, [this] {
            if (!completed || prompt || !handoff) return;
            if (!source || deadline.remainingTime() <= 0) return stop();
            if (handoff->peer() >= 0) return finish(true);
            input.setEnabled(false);
            if (!handoff->acceptPeer(*source)) return stop();
            input.setSocket(handoff->peer());
            input.setEnabled(true);
        });
        connect(&exited, &QSocketNotifier::activated, this, &WindowLaunch::stop);
        connect(&deadline, &QTimer::timeout, this, &WindowLaunch::stop);
        connect(&seat, &Seat::revoked, this, &WindowLaunch::stop);
    }
    ~WindowLaunch() override { dismiss(); }

    QString path() const { return handoff ? handoff->path() : QString{}; }

    // Call on the login owner's GUI thread. False means no callback was
    // registered. Discard a failed launch.
    bool arm(int32_t androidUser, std::function<void(bool)> result) {
        if (!handoff || completed || !result || !source || androidUser < 0 ||
                !qobject_cast<QApplication*>(QCoreApplication::instance()) ||
                QThread::currentThread() != QCoreApplication::instance()->thread() ||
                thread() != QThread::currentThread() || source->thread() != thread() ||
                QGuiApplication::platformName() != QStringLiteral("wayland")) return false;
        pinned.reset(fcntl(source->server.value, F_DUPFD_CLOEXEC, 3));
        if (!ready() || !seat.acquire() || !handoff) {
            stop();
            return false;
        }
        ticket.androidUser = androidUser;
        completed = std::move(result);
        exited.setSocket(pinned.value);
        exited.setEnabled(true);
        const bool turkish = QLocale().language() == QLocale::Turkish;
        prompt = new QMessageBox;
        prompt->setAttribute(Qt::WA_QuitOnClose, false);
        prompt->setOption(QMessageBox::Option::DontUseNativeDialog);
        prompt->setTextFormat(Qt::PlainText);
        prompt->setWindowTitle(turkish ? QStringLiteral("Android pencereleri")
                                       : QStringLiteral("Android windows"));
        prompt->setText((turkish ? QStringLiteral("%1 uygulamaları masaüstünde açılsın mı?")
                                 : QStringLiteral("Allow %1 apps to open on the desktop?")).arg(source->rom));
        prompt->setInformativeText((turkish
            ? QStringLiteral("Android kullanıcısı %1 bu oturumda yalnızca kendi pencerelerindeki dokunma ve işaretçi hareketlerini alabilir.")
            : QStringLiteral("Android user %1 can receive touch and pointer input in its windows only for this session.")).arg(androidUser));
        auto* cancel = prompt->addButton(turkish ? QStringLiteral("Vazgeç") : QStringLiteral("Cancel"),
                                         QMessageBox::RejectRole);
        auto* allow = prompt->addButton(turkish ? QStringLiteral("İzin ver") : QStringLiteral("Allow"),
                                        QMessageBox::AcceptRole);
        prompt->setDefaultButton(cancel);
        prompt->setEscapeButton(cancel);
        prompt->setWindowModality(Qt::ApplicationModal);
        connect(prompt, &QDialog::finished, this, [this, allow](int) {
            if (prompt && prompt->clickedButton() == allow) approve();
            else stop();
        });
        deadline.start(25000);
        prompt->show();
        return true;
    }

    bool running() const { return launcher.running(); }
    void stop() { finish(false); }
};
} // namespace uke::session
