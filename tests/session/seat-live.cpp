// SPDX-License-Identifier: MIT
#include "../../boot/session/frontend.hpp"
#include "../../boot/session/launcher.hpp"
#include "../../boot/session/window-handoff.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <QDBusMetaType>
#include <QDBusVirtualObject>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QThread>
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <sys/pidfd.h>

using namespace uke::session;
constexpr auto root = "/org/freedesktop/login1";
constexpr auto service = "org.freedesktop.login1";
constexpr auto manager = "org.freedesktop.login1.Manager";
constexpr auto session = "org.freedesktop.login1.Session";
constexpr auto properties = "org.freedesktop.DBus.Properties";
constexpr auto path = "/org/freedesktop/login1/session/one";
using User = QPair<uint, QDBusObjectPath>;
using Place = QPair<QString, QDBusObjectPath>;

struct Login final : QDBusVirtualObject {
    char state = 'g';
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& msg, const QDBusConnection& bus) override {
        if (msg.interface() == manager && msg.member() == "GetSessionByPID" && msg.path() == root) {
            QDBusReply<uint> caller = bus.interface()->servicePid(msg.service());
            if (!caller.isValid() || !caller.value() || caller.value() != msg.arguments().value(0).toUInt())
                return false;
            QDBusObjectPath object(state == 'p' ? root : path);
            return bus.send(msg.createReply(QVariant::fromValue(object)));
        }
        if (msg.interface() != properties || msg.member() != "GetAll") return false;
        if (msg.path() == root && msg.arguments().value(0).toString() == manager) {
            QVariantMap flags{{"PreparingForSleep", state == 's'}, {"PreparingForShutdown", state == 'd'}};
            return bus.send(msg.createReply(QVariant(flags)));
        }
        if (msg.path() != path || msg.arguments().value(0).toString() != session) return false;
        QVariantMap snapshot{
            {"Active", state != 'a'}, {"Remote", state == 'r'}, {"LockedHint", state == 'l'},
            {"Class", QString(state == 'c' ? "greeter" : "user")},
            {"State", QString(state == 'b' ? "online" : "active")},
            {"Type", QString(state == 'x' ? "x11" : "wayland")},
            {"User", QVariant::fromValue(User(getuid() + (state == 'u'), QDBusObjectPath("/user")))},
            {"Seat", QVariant::fromValue(Place(state == 'n' ? "" : "seat0", QDBusObjectPath("/seat")))}
        };
        if (state == 'm') snapshot.remove("User");
        if (state == 'w') snapshot["Active"] = 1;
        if (state == 'h') snapshot.remove("LockedHint");
        return bus.send(msg.createReply(QVariant(snapshot)));
    }
    void action(QDBusConnection bus, char cmd) {
        auto signal = QDBusMessage::createSignal;
        if (cmd == 'O') bus.unregisterService(service);
        else if (cmd == 'F') bus.registerService(service);
        else if (cmd == 'S' || cmd == 'P')
            bus.send(signal(root, manager, cmd == 'S' ? "PrepareForSleep" : "PrepareForShutdown") << true);
        else if (cmd == 'R' || cmd == 'Z')
            bus.send(signal(root, manager, "SessionRemoved") << QString("one")
                     << QDBusObjectPath(cmd == 'R' ? path : "/other"));
        else if (cmd == 'L') bus.send(signal(path, session, "Lock"));
        else if (cmd == 'I' || cmd == 'A' || cmd == 'H' || cmd == 'N') {
            QVariantMap update;
            QStringList invalid;
            if (cmd == 'I') invalid << "LockedHint";
            if (cmd == 'A') update["Active"] = false;
            if (cmd == 'H') update["LockedHint"] = true;
            if (cmd == 'N') update["IdleHint"] = true;
            bus.send(signal(path, properties, "PropertiesChanged") << QString(session) << update << invalid);
        } else state = cmd;
        std::cout << "ready" << std::endl;
    }
};

static int server(QDBusConnection bus) {
    qDBusRegisterMetaType<User>();
    qDBusRegisterMetaType<Place>();
    Login login;
    if (!bus.registerVirtualObject(root, &login, QDBusConnection::SubPath) ||
            !bus.registerService(service)) return 2;
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, [&] {
        char cmd;
        if (read(STDIN_FILENO, &cmd, 1) != 1) return QCoreApplication::quit();
        login.action(bus, cmd);
    });
    std::cout << "ready" << std::endl;
    return QCoreApplication::exec();
}

static void require(bool ok, char step) {
    if (!ok) {
        std::cerr << "login1 check failed at " << step << std::endl;
        std::exit(1);
    }
}

// Fake a broken host on the private test mount. Check that even a
// well-formed descriptor cannot survive a malformed transfer in ART.
static void rejectTickets() {
    WindowHandoff handoff;
    QProcess guest;
    guest.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    guest.start("/canvas/frames-canvas.sh", {"--handoff", handoff.path()});
    require(guest.waitForStarted(3000) && guest.write("n", 1) == 1 && guest.waitForBytesWritten(2000), 'n');
    for (char kind : std::string("MSL02URFD")) {
        pollfd event{handoff.descriptor(), POLLIN, 0};
        require(poll(&event, 1, 12000) == 1 && (event.revents & POLLIN), kind);
        frames::Fd channel(accept4(event.fd, nullptr, nullptr, SOCK_CLOEXEC));
        int pair[2];
        require(channel.value >= 0 && !socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair), kind);
        frames::Fd probe(pair[0]), offered(pair[1]);
        if (kind == 'F') offered.reset(open("/dev/null", O_RDONLY | O_CLOEXEC));
        if (kind == 'D') offered.reset(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
        require(offered.value >= 0, kind);
        char ticket[17] = "UKW4";
        ticket[8] = 1;
        char echo[16];
        require(recv(channel.value, echo, sizeof(echo), MSG_TRUNC) == sizeof(echo) &&
                !memcmp(ticket, echo, sizeof(echo)), kind);
        if (kind == 'M') ticket[0] = '?';
        if (kind == 'U') ticket[4] = 1;
        if (kind == 'R') ticket[8] = 2;
        const size_t length = kind == 'S' ? 15 : kind == 'L' ? 17 : 16;
        iovec data{ticket, length};
        msghdr message{};
        message.msg_iov = &data;
        message.msg_iovlen = 1;
        alignas(cmsghdr) char control[CMSG_SPACE(2 * sizeof(int))]{};
        if (kind != '0') {
            int rights[2]{offered.value, offered.value};
            const auto n = kind == '2' ? sizeof(rights) : sizeof(int);
            message.msg_control = control;
            message.msg_controllen = CMSG_SPACE(n);
            auto header = CMSG_FIRSTHDR(&message);
            header->cmsg_level = SOL_SOCKET;
            header->cmsg_type = SCM_RIGHTS;
            header->cmsg_len = CMSG_LEN(n);
            memcpy(CMSG_DATA(header), rights, n);
        }
        require(sendmsg(channel.value, &message, MSG_NOSIGNAL) == ssize_t(length), kind);
        offered.reset();
        channel.reset();
        pollfd closed{probe.value, 0, 0};
        require(poll(&closed, 1, 3000) == 1 && (closed.revents & POLLHUP), kind);
    }
    require(guest.waitForFinished(5000) && guest.exitStatus() == QProcess::NormalExit &&
            !guest.exitCode(), 'n');
}

static void closeDialogs(QApplication& app) {
    int pair[2], lost = 0;
    require(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair), 'x');
    frames::Fd client(pair[0]), server(pair[1]);
    WindowDecisions owner([&] { ++lost; });
    require(owner.attach(client.value), 'd');
    client.reset();
    using D = WindowDecision;
    auto send = [&](D::Action action, int seq, int request) {
        require(frames::sendPacket(server.value, D{0x31444b55, action, seq, request}), 's');
    };
    auto show = [&](int seq, int request) {
        send(D::ask, seq, request);
        QElapsedTimer time;
        time.start();
        while (!app.activeModalWidget() && time.elapsed() < 2000) {
            app.processEvents();
            QThread::msleep(2);
        }
        auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
        require(box && box->isVisible() && box->informativeText().contains(QString::number(request)) &&
                box->buttonRole(box->defaultButton()) == QMessageBox::RejectRole &&
                box->escapeButton() == box->defaultButton(), 'b');
        return box;
    };
    auto reply = [&](D::Action action, int seq, int request) {
        D answer;
        frames::Fd extra;
        require(frames::receive(server.value, answer, extra) && answer.action == action &&
                answer.sequence == seq && answer.request == request, 'r');
    };
    show(1, 17)->defaultButton()->click();
    reply(D::keep, 1, 17);
    show(2, 18)->reject();
    reply(D::keep, 2, 18);
    show(3, 19);
    send(D::withdraw, 3, 19);
    QElapsedTimer time;
    time.start();
    while (app.activeModalWidget() && time.elapsed() < 2000) {
        app.processEvents();
        QThread::msleep(2);
    }
    require(!app.activeModalWidget() && !lost, 'w');
    auto* box = show(4, 17);
    for (auto* button : box->buttons()) {
        if (box->buttonRole(button) == QMessageBox::DestructiveRole) {
            button->click();
            break;
        }
    }
    reply(D::confirm, 4, 17);
    if (qgetenv("UKE_GUEST_ROOT").isEmpty()) {
        show(5, 21);
        time.restart();
        while (app.activeModalWidget() && time.elapsed() < 28000) {
            app.processEvents();
            QThread::msleep(20);
        }
        require(time.elapsed() >= 24500 && !app.activeModalWidget(), 'T');
        reply(D::keep, 5, 21);
        std::cout << "PASS unanswered Qt close prompt kept the Android window" << std::endl;
        show(6, 22);
    } else show(5, 21);
    server.reset();
    time.restart();
    while (!lost && time.elapsed() < 2000) {
        app.processEvents();
        QThread::msleep(2);
    }
    require(lost == 1 && !app.activeModalWidget(), 'l');
    std::cout << "PASS Qt window close, safe default, cancellation, withdrawal and logout" << std::endl;
}

int main(int argc, char** argv) {
    if (argc == 4 && QString(argv[1]) == "--mapped" && qgetenv("UKE_TEST_SUBIDS") == "1") {
        QCoreApplication app(argc, argv);
        const MappedSystem expected{QByteArray(argv[2]).toUInt(), QByteArray(argv[3]).toUInt()};
        require(expected.valid() && expected.uid != getuid() && expected.gid != getgid(), 'M');
        WindowSignal runtime(QStringLiteral("PenguinOS-17-GApps"), expected);
        for (char test : std::string("UGS")) {
            QProcess worker;
            worker.start("/usr/bin/unshare", {"--map-root-user", "--map-auto",
                         "--setuid", test == 'U' ? "1001" : "1000",
                         "--setgid", test == 'G' ? "1001" : "1000",
                         "--", "/usr/bin/sh", "-c", "echo ready; read -r line"});
            require(worker.waitForReadyRead(5000) && worker.readLine() == "ready\n", test);
            frames::Fd pin(pidfd_open(worker.processId(), 0));
            require(pin.value >= 0 && expected.matches(pin.value) == (test == 'S') &&
                    runtime.pinServer(pin.value) == (test == 'S'), test);
            require(worker.write("stop\n") == 5 && worker.waitForFinished(2000) &&
                    !worker.exitCode() && !expected.matches(pin.value), test);
        }
        std::cout << "PASS subordinate UID and GID for AID_SYSTEM, wrong identities and exit\n";
        return 0;
    }
    if (qgetenv("UKE_SEAT_FIXTURE") != "private" || qgetenv("DBUS_SESSION_BUS_ADDRESS").isEmpty()
            || qEnvironmentVariableIsSet("DBUS_SYSTEM_BUS_ADDRESS")
            || qgetenv("WAYLAND_DISPLAY") != "uke-seat") return 1;
    if (argc == 2 && QString(argv[1]) == "--server") {
        QCoreApplication app(argc, argv);
        return server(QDBusConnection::sessionBus());
    }
    if (argc == 5 && QString(argv[1]) == "--pin") {
        char start;
        const auto path = QByteArray(argv[2]);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        require(path.startsWith(qgetenv("XDG_RUNTIME_DIR") + "/uke-") &&
                size_t(path.size()) < sizeof(address.sun_path) &&
                read(STDIN_FILENO, &start, 1) == 1 && start == 'y', 'k');
        memcpy(address.sun_path, path.constData(), path.size() + 1);
        frames::Fd client(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
        require(!::connect(client.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)), 'k');
        QFile file(argv[4]);
        require(file.open(QIODevice::ReadOnly), 'k');
        const auto echo = file.readAll();
        require(echo.size() == 16 && send(client.value, echo.constData(), 16, MSG_NOSIGNAL) == 16, 'k');
        // Keep a second copy outside the pinned worker. Its death must
        // revoke the launch even without EOF on the decisions channel.
        require(frames::sendPacket(QByteArray(argv[3]).toInt(), WindowTicket{0x34574b55, 0, 1},
                                   client.value), 'k');
        return read(STDIN_FILENO, &start, 1) == 0 ? 0 : 1;
    }
    const bool launch = argc == 2 && QString(argv[1]) == "--launch";
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    // Keep the login service separate from KWin so we can also lose the bus.
    QProcess daemon;
    QStringList args{"--session", "--nofork", "--print-address=1"};
    if (launch) {
        require(access("/run/dbus/system_bus_socket", F_OK) == -1 && errno == ENOENT, 'b');
        args << "--address=unix:path=/run/dbus/system_bus_socket";
    }
    daemon.start("dbus-daemon", args);
    require(daemon.waitForReadyRead(3000), 'B');
    auto address = QString::fromUtf8(daemon.readLine().trimmed());
    require(address.startsWith("unix:"), 'B');
    auto bus = QDBusConnection::connectToBus(address, "fixture");
    QProcess owner;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("DBUS_SESSION_BUS_ADDRESS", address);
    owner.setProcessEnvironment(env);
    owner.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    owner.start(app.applicationFilePath(), {"--server"});
    auto command = [&](char cmd) {
        if (cmd != '-') require(owner.write(&cmd, 1) == 1, cmd);
        require(owner.waitForReadyRead(2000) && owner.readLine() == "ready\n", cmd);
    };
    command('-');
    if (launch) {
        using namespace control;
        closeDialogs(app);
        command('l');
        try {
            Launcher denied;
            auto unused = denied.start(Launcher::Mode::windows);
            require(false, 'l');
        } catch (const std::runtime_error&) {}
        command('g');
        const MappedSystem mapping{getuid(), getgid()};
        const WindowTicket valid{0x34574b55, 0, 1};
        for (char failure : std::string("UGPX")) {
            WindowHandoff handoff;
            Launcher launcher;
            frames::Fd client(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
            const auto path = QFile::encodeName(handoff.path());
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            require(size_t(path.size()) < sizeof(address.sun_path), failure);
            memcpy(address.sun_path, path.constData(), path.size() + 1);
            require(!::connect(client.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)), failure);
            frames::Fd pid(pidfd_open(failure == 'P' ? owner.processId() : getpid(), 0));
            require(pid.value >= 0, failure);
            require(!handoff.acceptPeer({getuid() + (failure == 'U'), getgid() + (failure == 'G')},
                                        failure == 'X' ? client.value : pid.value), failure);
            char byte;
            require(!launcher.running() && handoff.descriptor() == -1 && !QFile::exists(handoff.path()) &&
                    handoff.takePeer(mapping, pid.value, valid).value < 0 &&
                    recv(client.value, &byte, 1, MSG_DONTWAIT) == 0, failure);
        }
        std::cout << "PASS window handoff refused wrong UID, unrelated process, invalid pidfd and reuse\n";
        for (char failure : std::string("URMSLF")) {
            WindowHandoff handoff;
            frames::Fd client(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
            frames::Fd pid(pidfd_open(getpid(), 0));
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            const auto path = QFile::encodeName(handoff.path());
            require(size_t(path.size()) < sizeof(address.sun_path), failure);
            memcpy(address.sun_path, path.constData(), path.size() + 1);
            require(!::connect(client.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) &&
                    handoff.acceptPeer(mapping, pid.value) && handoff.peer() >= 0, failure);
            auto echo = valid;
            if (failure == 'U') ++echo.androidUser;
            if (failure == 'R') ++echo.serial;
            if (failure == 'M') --echo.magic;
            if (failure == 'F') require(frames::sendPacket(client.value, echo, pid.value), failure);
            else {
                char packet[17]{};
                memcpy(packet, &echo, sizeof(echo));
                const int size = failure == 'S' ? 15 : failure == 'L' ? 17 : 16;
                require(send(client.value, packet, size, MSG_NOSIGNAL) == size, failure);
            }
            require(handoff.takePeer(mapping, pid.value, valid).value < 0 &&
                    handoff.peer() < 0 && !handoff.acceptPeer(mapping, pid.value), failure);
        }
        std::cout << "PASS stale, malformed and descriptor-bearing window requests rejected\n";
        const auto rom = QStringLiteral("PenguinOS-17-GApps");
        for (auto name : {rom + "\n", QString(65, 'a'), QString(), QString("<b>ROM</b>")}) {
            try {
                WindowSignal invalid(name, mapping);
                require(false, 'i');
            } catch (const std::invalid_argument&) {}
        }
        for (auto ids : {MappedSystem{0, getgid()}, MappedSystem{getuid(), 65534}}) {
            try {
                WindowSignal invalid(rom, ids);
                require(false, 'u');
            } catch (const std::invalid_argument&) {}
        }
        WindowSignal signal(rom, mapping);
        {
            WindowLaunch early(signal);
            require(!early.arm(0, [](bool) { require(false, 'E'); }) && early.path().isEmpty(), 'e');
            frames::Fd self(pidfd_open(getpid(), 0)), other(pidfd_open(owner.processId(), 0));
            require(!signal.pinServer(STDIN_FILENO) && signal.pinServer(self.value) &&
                    !signal.pinServer(other.value) && !signal.pinServer(self.value), 'p');
        }
        auto consent = [&](int user) {
            auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
            require(box && box->isVisible() && box->textFormat() == Qt::PlainText &&
                    box->text().contains(rom) && box->informativeText().contains(QString::number(user)) &&
                    box->buttonRole(box->defaultButton()) == QMessageBox::RejectRole &&
                    box->escapeButton() == box->defaultButton(), 'c');
            return box;
        };
        auto approve = [&](int user) {
            auto* box = consent(user);
            for (auto* button : box->buttons()) {
                if (box->buttonRole(button) == QMessageBox::AcceptRole) {
                    button->click();
                    return;
                }
            }
            require(false, 'y');
        };
        for (char event : std::string("CRLSlDXT")) {
            if (event == 'T' && !qgetenv("UKE_GUEST_ROOT").isEmpty()) continue;
            QProcess worker;
            if (event == 'X') {
                worker.start("/usr/bin/sleep", {"10"});
                require(worker.waitForStarted(2000), event);
            }
            frames::Fd pin(pidfd_open(event == 'X' ? worker.processId() : getpid(), 0));
            int refused = 0;
            auto report = [&](bool sent) { require(!sent, event); ++refused; };
            std::optional<WindowSignal> temporary;
            if (event == 'D' || event == 'X')
                require(temporary.emplace(rom, mapping).pinServer(pin.value), event);
            auto& source = temporary ? *temporary : signal;
            WindowLaunch pending(source);
            auto path = pending.path();
            require(!path.isEmpty() && WindowLaunch(source).path().isEmpty(), event);
            QFile request(source.path());
            require(request.open(QIODevice::ReadOnly) && request.size() == 0, event);
            require(!pending.arm(-1, report) &&
                    !app.activeModalWidget() && !refused, event);
            require(pending.arm(12, report) && WindowLaunch(source).path().isEmpty(), event);
            pin.reset();
            auto* box = consent(12);
            require(!pending.running() && request.size() == 0 && !refused, event);
            QElapsedTimer timer;
            timer.start();
            if (event == 'C') box->defaultButton()->click();
            else if (event == 'R') box->reject();
            else if (event == 'D') temporary.reset();
            else if (event == 'X') {
                worker.kill();
                require(worker.waitForFinished(2000), event);
            } else if (event == 'l') {
                command('l');
                approve(12);
                command('g');
            } else if (event != 'T') command(event);
            while (!refused && timer.elapsed() < (event == 'T' ? 28000 : 2000)) {
                app.processEvents();
                QThread::msleep(10);
            }
            require(refused == 1 && !pending.running() && !QFile::exists(path) &&
                    !app.activeModalWidget() && request.size() == 0, event);
            pending.stop();
            require(refused == 1, event);
            if (event != 'D') {
                WindowLaunch again(source);
                require(!again.path().isEmpty(), event);
                pending.stop();
                require(WindowLaunch(source).path().isEmpty(), event);
                if (event == 'X') require(!again.arm(12, report) && refused == 1, event);
            }
            if (event == 'T') {
                require(timer.elapsed() >= 25000 && timer.elapsed() < 28000, event);
                std::cout << "PASS unanswered launch prompt left the guest idle" << std::endl;
            }
        }
        std::cout << "PASS local consent before guest signal, revocation and fresh seat check" << std::endl;
        std::cout << "PASS immutable ROM and server pin, exclusive launch and clean retry" << std::endl;
        for (char event : std::string("LSBT")) {
            if (event == 'T' && qgetenv("UKE_GUEST_ROOT").isEmpty()) continue;
            WindowLaunch waiting(signal);
            const auto path = waiting.path();
            int refused = 0;
            auto report = [&](bool sent) { require(!sent, event); ++refused; };
            QFile request(signal.path());
            require(request.open(QIODevice::ReadOnly), event);
            auto before = request.readAll();
            require(waiting.arm(12, report) && !waiting.arm(12, report), event);
            require(request.seek(0) && request.readAll() == before, event);
            approve(12);
            WindowTicket ticket;
            require(request.seek(0) && request.read(reinterpret_cast<char*>(&ticket), sizeof(ticket)) ==
                    sizeof(ticket) && ticket.valid() && ticket.androidUser == 12 && request.atEnd() &&
                    request.seek(0) && request.readAll() != before && !refused, event);
            frames::Fd pending;
            if (event == 'B') {
                pending.reset(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
                sockaddr_un address{};
                address.sun_family = AF_UNIX;
                const auto name = QFile::encodeName(path);
                require(size_t(name.size()) < sizeof(address.sun_path), event);
                memcpy(address.sun_path, name.constData(), name.size() + 1);
                require(!::connect(pending.value, reinterpret_cast<sockaddr*>(&address),
                                   sizeof(address)), event);
                QElapsedTimer timer;
                timer.start();
                while (QFile::exists(path) && timer.elapsed() < 1500) app.processEvents();
                require(!QFile::exists(path) && !refused && !waiting.running(), event);
                command('L');
            } else if (event != 'T') command(event);
            QElapsedTimer elapsed;
            elapsed.start();
            while (!refused && elapsed.elapsed() < (event == 'T' ? 17500 : 2000)) {
                app.processEvents();
                QThread::msleep(event == 'T' ? 20 : 2);
            }
            require(refused == 1 && !waiting.running() && !QFile::exists(path) &&
                    !waiting.arm(12, report), event);
            waiting.stop();
            require(refused == 1, event);
            if (event == 'B') {
                char byte;
                require(recv(pending.value, &byte, 1, MSG_DONTWAIT) == 0, event);
                std::cout << "PASS lock between authenticated connection and ticket echo" << std::endl;
            }
            if (event == 'T') {
                require(elapsed.elapsed() > 14000, event);
                std::cout << "PASS absent Android worker timed out and released the socket" << std::endl;
            }
        }
        std::cout << "PASS pending Android transfer cancelled on lock and sleep" << std::endl;
        {
            WindowSignal runtime(rom, mapping);
            WindowLaunch session(runtime);
            int pair[2];
            require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0, 'k');
            frames::Fd monitor(pair[0]), side(pair[1]), retained, endpoint;
            QProcess worker;
            worker.setChildProcessModifier([fd = side.value] {
                if (fcntl(fd, F_SETFD, 0) < 0) _exit(126);
            });
            worker.start(app.applicationFilePath(), {"--pin", session.path(), QString::number(side.value),
                                                     runtime.path()});
            require(worker.waitForStarted(2000), 'k');
            side.reset();
            frames::Fd pin(pidfd_open(worker.processId(), 0));
            int sent = 0;
            require(runtime.pinServer(pin.value) &&
                    session.arm(0, [&](bool ok) { require(ok, 'k'); ++sent; }), 'k');
            pin.reset();
            approve(0);
            require(worker.write("y", 1) == 1 && worker.waitForBytesWritten(2000), 'k');
            QElapsedTimer timer;
            timer.start();
            while (!sent && timer.elapsed() < 4000) {
                app.processEvents();
                QThread::msleep(2);
            }
            WindowTicket transfer;
            pollfd available{monitor.value, POLLIN, 0};
            require(sent == 1 && session.running() && poll(&available, 1, 1000) == 1 &&
                    frames::receive(monitor.value, transfer, retained) &&
                    frames::receive(retained.value, transfer, endpoint) &&
                    WindowLaunch(runtime).path().isEmpty(), 'K');
            worker.closeWriteChannel();
            require(worker.waitForFinished(2000) && worker.exitCode() == 0, 'k');
            timer.restart();
            while (session.running() && timer.elapsed() < 2000) {
                app.processEvents();
                QThread::msleep(2);
            }
            pollfd closed{endpoint.value, 0, 0};
            require(!session.running() && sent == 1 && poll(&closed, 1, 2000) == 1 &&
                    (closed.revents & POLLHUP) && !WindowLaunch(runtime).path().isEmpty(), 'K');
            std::cout << "PASS server exit revoked live windows despite retained channels" << std::endl;
        }
        for (char key : std::string("LSQ")) {
            Launcher launcher;
            bool windows = key != 'S';
            auto mode = windows ? Launcher::Mode::windows : Launcher::Mode::outputs;
            // Deliberately omit CLOEXEC. Neither this unrelated descriptor
            // nor the returned guest endpoint may survive in the frontend.
            int extra[2];
            require(socketpair(AF_UNIX, SOCK_STREAM, 0, extra) == 0, 'x');
            frames::Fd sentinel(extra[0]), stray(extra[1]);
            auto peer = launcher.start(mode);
            stray.reset();
            pollfd leaked{sentinel.value, 0, 0};
            require(poll(&leaked, 1, 1000) == 1 && (leaked.revents & POLLHUP), 'f');
            require(launcher.running() && privateChannel(peer.value), 'r');
            try {
                auto unused = launcher.start(mode);
                require(false, '2');
            } catch (const std::logic_error&) {}
            require(frames::sendPacket(peer.value, message(windows ? Action::windows : Action::mappedOutputs)), 's');
            if (windows) require(frames::sendPacket(peer.value, message(Action::open, 0, 1)), 'o');
            auto next = [&](Command& msg, frames::Fd& pipe) {
                pollfd watch{peer.value, POLLIN, 0};
                return poll(&watch, 1, 5000) == 1 && frames::receive(peer.value, msg, pipe);
            };
            const int count = windows ? 1 : 2;
            frames::Fd channels[2];
            int primary = 0;
            for (int i = 0; i < count; i++) {
                Command offer;
                require(next(offer, channels[i]), 'e');
                if (offer.action == Action::primaryOffer) primary++;
                require(windows ? offer.action == Action::offer && offer.request == 1 :
                        offer.action == Action::primaryOffer || offer.action == Action::secondaryOffer, 'm');
                require(frames::sendPacket(peer.value, message(Action::bound, offer.view, offer.request,
                        windows ? 37 : 0)), 'a');
            }
            require(primary == (windows ? 0 : 1), 'p');
            for (int i = 0; i < count; i++) {
                Command start;
                frames::Fd none;
                require(next(start, none) && start.action == Action::start, 't');
            }
            if (key == 'Q') peer.reset();
            else command(key);
            QElapsedTimer timer;
            timer.start();
            while (launcher.running() && timer.elapsed() < 4000) {
                app.processEvents();
                QThread::msleep(2);
            }
            require(!launcher.running(), key);
            for (int i = 0; i < count; i++) {
                pollfd state{channels[i].value, 0, 0};
                require(poll(&state, 1, 2000) == 1 && (state.revents & POLLHUP), key);
            }
            launcher.stop();
        }
        auto canvas = [&](bool tasks, bool across = false) {
            Launcher launcher;
            WindowSignal guestSignal(rom, mapping);
            std::optional<WindowLaunch> mounted;
            auto running = [&] { return mounted ? mounted->running() : launcher.running(); };
            QProcess guest;
            guest.setProcessChannelMode(QProcess::ForwardedErrorChannel);
            auto line = [&] {
                QElapsedTimer timer;
                timer.start();
                while (!guest.canReadLine() && guest.state() != QProcess::NotRunning &&
                       timer.elapsed() < 16000) {
                    app.processEvents();
                    guest.waitForReadyRead(20);
                }
                return guest.readLine().trimmed();
            };
            if (across) {
                auto path = mounted.emplace(guestSignal).path();
                guest.start("/canvas/frames-canvas.sh", {"--handoff", path, guestSignal.path()});
                require(guest.waitForStarted(3000), 'g');
                QByteArray info;
                for (int i = 0; i < 32; ++i) {
                    const auto field = line();
                    require(!field.isEmpty(), 'i');
                    info += field;
                    if (field == "}") break;
                }
                int pid = QJsonDocument::fromJson(info).object().value("child-pid").toInt();
                require(pid > 1, 'p');
                frames::Fd pinned(pidfd_open(pid, 0));
                require(pinned.value >= 0, 'P');
                require(guest.write("h", 1) == 1 && guest.waitForBytesWritten(2000), 'h');
                require(line() == "WATCHING", 'W');
                int delivered = 0;
                require(guestSignal.pinServer(pinned.value), 'P');
                pinned.reset();
                require(mounted->arm(0, [&](bool sent) {
                    require(sent, 'D');
                    ++delivered;
                }), 'a');
                require(!delivered && !running(), 'a');
                approve(0);
                QElapsedTimer elapsed;
                elapsed.start();
                while (!delivered && elapsed.elapsed() < 16000) {
                    app.processEvents();
                    QThread::msleep(2);
                }
                require(delivered == 1 && mounted->path().isEmpty() && !QFile::exists(path), 'D');
                require(WindowLaunch(guestSignal).path().isEmpty(), 'D');
            } else {
                auto peer = launcher.start(tasks ? Launcher::Mode::windows : Launcher::Mode::outputs);
                guest.setChildProcessModifier([fd = peer.value] {
                    if (fcntl(fd, F_SETFD, 0) < 0) _exit(126);
                });
                guest.start("/canvas/frames-canvas.sh", {QString::number(peer.value)});
                require(guest.waitForStarted(3000), 'g');
                peer.reset();
                require(guest.write(tasks ? "w" : "o", 1) == 1 && guest.waitForBytesWritten(2000), 'o');
            }
            QList<QByteArray> live;
            if (tasks) {
                auto pair = line().split(' ');
                require(pair.size() == 3 && pair[0] == "PAIR" && pair[1].toULongLong() &&
                        pair[2].toULongLong() && pair[1] != pair[2], 'w');
            } else {
                auto first = line().split(' '), second = line().split(' ');
                require(first.size() == 2 && second.size() == 2 &&
                        ((first[0] == "HOME" && second[0] == "PAINTED") ||
                         (first[0] == "PAINTED" && second[0] == "HOME")) &&
                        first[1].toULongLong() && second[1].toULongLong() && first[1] != second[1], 'v');
                live = {first[1], second[1]};
            }
            require(running(), 'r');
            command('L');
            // A per-view HUP may precede the control EOF. Each announced
            // output can retire once, and no new frame may follow the lock.
            for (;;) {
                const auto event = line();
                if (event == "DONE") break;
                const auto fields = event.split(' ');
                require(fields.size() == 2 && fields[0] == "RETIRED" &&
                        live.removeOne(fields[1]), 'd');
            }
            require((guest.state() == QProcess::NotRunning || guest.waitForFinished(5000)) &&
                    guest.exitStatus() == QProcess::NormalExit && !guest.exitCode(), 'q');
            app.processEvents();
            require(!running(), 'l');
        };
        if (!qgetenv("UKE_GUEST_ROOT").isEmpty()) {
            rejectTickets();
            canvas(false);
            std::cout << "PASS standalone frontend and ARM64 Canvas on both outputs" << std::endl;
            canvas(true);
            std::cout << "PASS standalone frontend and ARM64 task pair locked together" << std::endl;
            canvas(true, true);
            std::cout << "PASS private mount and pinned Android process received two task windows" << std::endl;
        }
        owner.closeWriteChannel();
        require(owner.waitForFinished(2000) && owner.exitCode() == 0, 'q');
        daemon.terminate();
        require(daemon.waitForFinished(2000), 'd');
        std::cout << "PASS launched Wayland frontend, FD isolation, windows, two outputs, lock, sleep and disconnect\n";
        return 0;
    }
    for (char key : std::string("parlcbxunmwhsd")) {
        command(key);
        Seat seat(bus);
        require(!seat.acquire(), key);
    }
    command('g');
    {
        frames::Fd loose(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
        require(loose.value >= 0 && !privateChannel(loose.value), 'j');
        Seat seat(bus);
        require(seat.acquire() && !seat.acquire(), 'g');
    }
    for (char key : std::string("LAIHSPROD")) {
        if (key == 'D') command('F');
        int pair[2], ended = 0;
        require(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair) == 0 && privateChannel(pair[0]) &&
                fcntl(pair[0], F_GETFD) == FD_CLOEXEC, 'f');
        frames::Fd peer(pair[1]);
        using namespace control;
        bool windows = std::string("LISR").find(key) != std::string::npos;
        Frontend gui(bus, frames::Fd{pair[0]}, windows ? Supervisor::Mode::windows :
                       Supervisor::Mode::outputs, [&] { ++ended; });
        require(frames::sendPacket(peer.value, message(windows ? Action::windows : Action::outputs)), 's');
        if (windows) require(frames::sendPacket(peer.value, message(Action::open, 0, 1)), 'o');
        auto pump = [&] { app.processEvents(); QThread::msleep(2); };
        QElapsedTimer timer;
        timer.start();
        const size_t count = windows ? 1 : 2;
        while (gui.count() != count && timer.elapsed() < 3000) pump();
        require(gui.count() == count, 'v');
        frames::Fd channels[2];
        for (size_t i = 0; i < count; ++i) {
            Command offer;
            require(frames::receive(peer.value, offer, channels[i]) && offer.action == Action::offer, 'e');
            require(frames::sendPacket(peer.value, message(Action::bound, offer.view, offer.request,
                                                           windows ? 37 : 0)), 'd');
        }
        for (size_t i = 0; i < count; ++i) {
            Command start;
            frames::Fd unused;
            timer.restart();
            while (!frames::receive(peer.value, start, unused) && timer.elapsed() < 2000) pump();
            require(start.action == Action::start && gui.bound(start.view), 't');
        }
        command('Z');
        command('N');
        // A signal sent by another connection must not revoke the session.
        require(bus.send(QDBusMessage::createSignal(path, session, "Lock")), 'y');
        timer.restart();
        while (timer.elapsed() < 35) pump();
        require(ended == 0, 'z');
        if (key == 'D') {
            daemon.terminate();
            require(daemon.waitForFinished(2000), key);
        } else command(key);
        timer.restart();
        while (!ended && timer.elapsed() < 2000) pump();
        char data;
        require(ended == 1 &&
                recv(peer.value, &data, 1, MSG_DONTWAIT) == 0, key);
        require(gui.count() == 0 && app.topLevelWindows().isEmpty(), key);
        for (size_t i = 0; i < count; ++i) {
            pollfd state{channels[i].value, POLLIN, 0};
            require(poll(&state, 1, 0) == 1 && (state.revents & POLLHUP), key);
        }
        gui.close();
        require(ended == 1, key);
    }
    owner.closeWriteChannel();
    require(owner.waitForFinished(2000) && owner.exitCode() == 0, 'q');
    std::cout << "PASS login1 snapshots, seat loss and GUI control shutdown\n";
}
