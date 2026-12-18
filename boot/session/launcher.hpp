// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include "seat.hpp"
#include <QCoreApplication>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <csignal>
#include <stdexcept>
#include <sys/prctl.h>

namespace uke::session {

// One local login and one frontend per launch. The enclosing session owner
// authenticates the ROM and obtains consent before transferring the result.
class Launcher final : public QObject {
    Seat seat;
    QProcess child;
    frames::Fd cutoff;
    bool used = false;
    bool stopped = false;

    static QProcessEnvironment environment() {
        const auto source = QProcessEnvironment::systemEnvironment();
        QProcessEnvironment env;
        for (auto key : {"HOME", "XDG_RUNTIME_DIR", "WAYLAND_DISPLAY", "LANG",
                         "LC_ALL", "LC_MESSAGES", "DBUS_SESSION_BUS_ADDRESS"}) {
            if (source.contains(key)) env.insert(key, source.value(key));
        }
        if (env.value("WAYLAND_DISPLAY").isEmpty() || env.value("XDG_RUNTIME_DIR").isEmpty() ||
                source.contains("WAYLAND_SOCKET"))
            throw std::runtime_error("expected a local Wayland display");
        env.insert("QT_QPA_PLATFORM", "wayland");
        env.insert("XDG_SESSION_TYPE", "wayland");
        env.insert("PATH", "/usr/bin");
        return env;
    }

public:
    enum class Mode { windows, outputs };

    Launcher() : seat(QDBusConnection::connectToBus(
            "unix:path=/run/dbus/system_bus_socket", "uke-session-launcher")) {
        connect(&seat, &Seat::revoked, this, &Launcher::stop);
        connect(&child, &QProcess::finished, this, [this] { stop(); });
    }

    ~Launcher() override {
        stop();
        if (child.state() != QProcess::NotRunning && !child.waitForFinished(1500)) {
            child.kill();
            child.waitForFinished(1500);
        }
    }

    // The returned anonymous endpoint is owned by the caller. A successful
    // exec establishes neither Android identity nor a presented first frame.
    [[nodiscard]] frames::Fd start(Mode mode) {
        if (used || stopped || !QCoreApplication::instance() ||
                QThread::currentThread() != QCoreApplication::instance()->thread() ||
                thread() != QThread::currentThread() || !getuid() ||
                getuid() != geteuid() || getgid() != getegid() ||
                (mode != Mode::windows && mode != Mode::outputs))
            throw std::logic_error("invalid Android session launch");
        used = true;
        child.setProcessEnvironment(environment());
        child.setWorkingDirectory("/");
        child.setStandardInputFile(QProcess::nullDevice());
        child.setStandardOutputFile(QProcess::nullDevice());
        child.setStandardErrorFile(QProcess::nullDevice());
        if (!seat.acquire() || stopped)
            throw std::runtime_error("no active local Wayland session");

        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
            throw std::runtime_error("cannot create session channel");
        cutoff.reset(pair[0]);
        frames::Fd guest(pair[1]);
        if (cutoff.value < 3 || guest.value < 3) {
            stop();
            throw std::runtime_error("missing standard descriptors");
        }
        // QProcess runs the child modifier before closing unrelated FDs.
        // Avoid inheriting a desktop file, bus, compositor or Android handle.
        using Flag = QProcess::UnixProcessFlag;
        QProcess::UnixProcessParameters options;
        options.flags = Flag::CloseFileDescriptors | Flag::ResetSignalHandlers | Flag::DisableCoreDumps;
        options.lowestFileDescriptorToClose = 4;
        child.setUnixProcessParameters(options);
        child.setChildProcessModifier([this, fd = cutoff.value, parent = getpid()] {
            if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent)
                child.failChildProcessModifier("lost session owner");
            if ((fd == 3 ? fcntl(fd, F_SETFD, 0) : dup2(fd, 3)) < 0)
                child.failChildProcessModifier("session endpoint", errno);
        });
        child.start("/usr/libexec/uke-android-session",
                    {mode == Mode::windows ? "--windows" : "--outputs"});
        if (!child.waitForStarted(3000) || stopped) {
            stop();
            throw std::runtime_error("cannot start Android presentation");
        }
        return guest;
    }

    void stop() {
        if (stopped) return;
        stopped = true;
        if (cutoff.value >= 0) {
            shutdown(cutoff.value, SHUT_RDWR);
            cutoff.reset();
        }
        if (child.state() != QProcess::NotRunning) {
            QTimer::singleShot(1500, this, [this] {
                if (child.state() != QProcess::NotRunning) child.kill();
            });
        }
    }

    bool running() const { return !stopped && child.state() == QProcess::Running; }
};
} // namespace uke::session
