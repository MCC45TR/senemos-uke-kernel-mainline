// SPDX-License-Identifier: MIT
#include "../../boot/session/supervisor.hpp"
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QtTest/qtesttouch.h>
#include <iostream>
#include <poll.h>

using namespace uke::session;
using namespace uke::session::frames;

static void require(bool ok, const char* failure) {
    if (!ok) throw std::runtime_error(failure);
}
static void waitFor(auto test, int limit = 6000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < limit) {
        QGuiApplication::processEvents();
        if (test()) return;
        QThread::msleep(5);
    }
    throw std::runtime_error("timeout");
}
static int peer(QProcess& process, int rounds, const QString& mode = {}) {
    int fds[2];
    require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) == 0, "socketpair");
    Fd remote(fds[1]);
    process.setChildProcessModifier([fd = remote.value] {
        if (fcntl(fd, F_SETFD, 0) < 0) _exit(2);
    });
    const QString dir = QCoreApplication::applicationDirPath();
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QStringList args{QString::number(remote.value), QString::number(rounds)};
    if (mode == "canvas" || mode == "tasks") {
        process.start(qEnvironmentVariable("UKE_SESSION_CANVAS"), {QString::number(remote.value)});
    } else if (!mode.isEmpty() && qEnvironmentVariableIsSet("UKE_SESSION_ART")) {
        process.start(qEnvironmentVariable("UKE_SESSION_ART"), {QString::number(remote.value), mode});
    } else if (!mode.isEmpty()) {
        process.start(qEnvironmentVariable("JAVA_HOME") + "/bin/java",
                      {"-Djava.library.path=" + dir, "-cp", dir, "org.senemos.session.SessionPeer",
                       QString::number(remote.value), mode});
    } else if (qEnvironmentVariableIsSet("UKE_FRAME_ARM64")) {
        process.start(qEnvironmentVariable("UKE_FRAME_ARM64"), args);
    } else {
        process.start(qEnvironmentVariable("JAVA_HOME") + "/bin/java",
                      QStringList{"-Djava.library.path=" + dir, "-cp", dir,
                                  "org.senemos.session.FramePeer"} + args);
    }
    require(process.waitForStarted(3000), "start Java peer");
    if (mode == "canvas" || mode == "tasks") {
        require(process.write(mode == "tasks" ? "t" : "o", 1) == 1 && process.waitForBytesWritten(3000),
                "select Android framework fixture");
    }
    return fds[0];
}
static void finish(QProcess& process, int rounds) {
    waitFor([&] { return process.state() == QProcess::NotRunning; });
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 &&
            process.readAllStandardOutput().trimmed() == "ACK " + QByteArray::number(rounds),
            "peer exited without acknowledgements");
}

static void inspectContacts() {
    QProcess producer;
    Fd link(peer(producer, 0));
    Packet route;
    route.view = 17;
    route.revision = 3;
    route.width = 3;
    route.height = 2;
    route.dpi = 240;
    route.milliHz = 90000;
    contacts::Packet p;
    p.view = route.view;
    p.revision = route.revision;
    p.serial = 1;
    p.sample.tool = contacts::finger;
    p.sample.count = 1;
    p.sample.points[0] = {93, contacts::down, 128, 64, 500};
    require(sendPacket(link.value, route) && sendPacket(link.value, p), "early input");
    pollfd ready{link.value, POLLIN, 0};
    Packet frame;
    Fd image;
    require(poll(&ready, 1, 5000) == 1 && receive(link.value, frame, image) &&
            frame.kind == Kind::pixels && frame.sameRoute(route), "missing contact test frame");
    frame.kind = Kind::consumed;
    require(sendPacket(link.value, frame), "release frame");
    for (int i = 0; i < 5; ++i) {
        auto bad = p;
        if (i == 0) ++bad.view;
        if (i == 1) --bad.revision;
        if (i == 2) ++bad.serial;
        if (i == 3) bad.sample.points[0].x = 3 * 256;
        if (i == 4) bad.sample.points[0].y = 2 * 256;
        require(sendPacket(link.value, bad), "contact refusal probe");
    }
    require(sendPacket(link.value, p) && sendPacket(link.value, p), "contact replay");
    p.revision = ++route.revision;
    p.serial++;
    require(sendPacket(link.value, route) && sendPacket(link.value, p), "pre-redraw input");
    finish(producer, 0);
    std::cerr << "PASS input rejection before frame, across routes, bounds, replay and resize\n";
}

static void inspectPixels() {
    QProcess producer;
    Fd link(peer(producer, 1));
    Packet route;
    route.view = 17;
    route.revision = 3;
    route.width = 91;
    route.height = 73;
    route.dpi = 240;
    route.milliHz = 90000;
    require(sendPacket(link.value, route), "send configure");
    pollfd ready{link.value, POLLIN, 0};
    require(poll(&ready, 1, 5000) == 1, "missing pixels");
    Packet p;
    Fd image;
    require(receive(link.value, p, image) && p.kind == Kind::pixels &&
            p.sameRoute(route) && p.serial == 1 && immutable(image.value, p.bytes()), "bad frame");
    require(fcntl(image.value, F_GETFD) & FD_CLOEXEC, "fd inheritance");
    require(ftruncate(image.value, 0) < 0 && pwrite(image.value, "x", 1, 0) < 0, "mutable frame");
    auto* data = static_cast<uint32_t*>(mmap(nullptr, p.bytes(), PROT_READ, MAP_SHARED, image.value, 0));
    require(data != MAP_FAILED, "mapping failure");
    for (uint32_t y = 0; y < p.height; ++y)
        for (uint32_t x = 0; x < p.width; ++x)
            require(data[y * p.width + x] == (x ? 0xff000047u | x << 16 | y << 8 : 0xff000000u),
                    "wrong pixels or padding");
    munmap(data, p.bytes());
    p.kind = Kind::consumed;
    require(sendPacket(link.value, p), "ack");
    finish(producer, 1);
}

static void badFrame(Views& views, const View& view, int scenario) {
    int fds[2];
    require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) == 0, "socketpair");
    Fd remote(fds[1]);
    bool lost = false;
    FrameChannel channel(Fd{fds[0]}, views, view, [&](ViewId id) { lost = id == view.id; });
    Packet p;
    Fd none;
    require(receive(remote.value, p, none), "configure missing");
    p.kind = Kind::pixels;
    p.serial = 1;
    if (scenario == 0) ++p.view;
    if (scenario == 1) ++p.revision;
    if (scenario == 2) --p.width;
    Fd memory(memfd_create("test-bad-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    require(memory.value >= 0 && ftruncate(memory.value, p.bytes() - (scenario == 3)) == 0, "buffer");
    if (scenario != 4) require(fcntl(memory.value, F_ADD_SEALS, seals) == 0, "seal");
    if (scenario == 5) {
        require(send(remote.value, &p, sizeof(p), MSG_NOSIGNAL) == sizeof(p), "missing file");
    } else {
        require(sendPacket(remote.value, p, memory.value), "send test image");
    }
    waitFor([&] { return lost; });
    require(channel.lastAccepted() == 0, "accepted invalid image");
}

static void lifetime() {
    std::map<ViewId, Fd> guests;
    std::map<ViewId, View> active;
    std::set<ViewId> lost;
    Presentation ui([&](const View& v, int borrowed) {
        if (v.task == 99) return false;
        auto [it, fresh] = guests.try_emplace(v.id, fcntl(borrowed, F_DUPFD_CLOEXEC, 3));
        require(fresh && it->second.value >= 0, "display offered twice");
        return true;
    }, [&](Change event, const View& view) {
        if (event == Change::configure) active[view.id] = view;
        if (event == Change::retire) active.erase(view.id);
    }, [&](ViewId id) { lost.insert(id); });
    auto closed = [&](ViewId id) {
        pollfd p{guests.at(id).value, POLLIN, 0};
        return poll(&p, 1, 0) == 1 && (p.revents & POLLHUP);
    };
    auto latest = [&](ViewId id) {
        Packet p;
        Fd none;
        do {
            require(receive(guests.at(id).value, p, none) && p.kind == Kind::configure &&
                    p.view == id, "missing view configuration");
        } while (p.revision < active.at(id).revision);
        require(p.revision == active.at(id).revision && int(p.width) == active.at(id).pixels.width(),
                "size disagreement");
        return p;
    };
    ui.showDisplays();
    waitFor([&] { return active.size() == 2 && guests.size() == 2; });
    ViewId detached = 0, kept = 0;
    for (const auto& [id, v] : active) {
        latest(id);
        if (v.output == "Virtual-1") detached = id;
        else kept = id;
    }
    require(detached && kept && lost.empty(), "bad display pair");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.disable"}) == 0, "disable");
    waitFor([&] { return active.size() == 1 && closed(detached); });
    require(!closed(kept), "unrelated output disconnected");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.enable"}) == 0, "enable");
    waitFor([&] { return active.size() == 2 && guests.size() == 3; });
    require(!active.contains(detached) && active.contains(kept), "stale hotplug channel");
    auto task = ui.showTask(73, "Scoped", {420, 250});
    waitFor([&] { return active.size() == 1 && active.contains(task); });
    for (const auto& [id, fd] : guests) if (id != task) require(closed(id), "display fd survived mode change");
    const auto first = latest(task);
    for (auto* w : QGuiApplication::topLevelWindows()) if (w->title() == "Scoped") w->resize(512, 275);
    waitFor([&] { return active.at(task).pixels == QSize(512, 275); });
    require(latest(task).revision > first.revision, "task configuration missing");
    // Submit the superseded revision after the resize. It must be released
    // without tearing down the live channel or presenting those pixels.
    Packet stale = first;
    stale.kind = Kind::pixels;
    stale.serial = 1;
    QByteArray rgba(int(stale.bytes()), char(0xff));
    int remote = guests.at(task).value;
    require(publish(remote, stale, reinterpret_cast<const uint8_t*>(rgba.constData()),
                    rgba.size(), stale.width * 4), "old frame");
    waitFor([&] { pollfd p{remote, POLLIN, 0}; return poll(&p, 1, 0) == 1; });
    Packet ack;
    Fd none;
    require(receive(remote, ack, none) && ack.kind == Kind::consumed && ack.sameRoute(first) &&
            !closed(task), "old frame not released");
    require(publish(remote, stale, reinterpret_cast<const uint8_t*>(rgba.constData()),
                    rgba.size(), stale.width * 4), "replayed serial");
    waitFor([&] { return lost.contains(task) && closed(task); });
    ui.removeTask(73);
    auto denied = ui.showTask(99, "Denied", {240, 200});
    waitFor([&] { return lost.contains(denied); });
    require(!guests.contains(denied), "unapproved task got a channel");
    auto transient = ui.showTask(87, "Transient", {200, 200});
    waitFor([&] { return guests.contains(transient); });
    ui.clear();
    require(active.empty() && closed(transient), "session teardown leaked a channel");
    std::cerr << "PASS display revocation, reconnect, stale resize, replay, denied task and logout\n";
}

static void sessionCycle(Supervisor::Mode mode) {
    QProcess process;
    const bool windows = mode == Supervisor::Mode::windows;
    int endCount = 0;
    std::set<TaskId> input;
    Supervisor owner(Fd{peer(process, 0, windows ? "windows" : "outputs")}, mode,
        [&] { ++endCount; }, [&](const View&, TaskId task, const Pointer&) { input.insert(task); });
    auto line = [&] {
        waitFor([&] { return process.canReadLine() || process.state() == QProcess::NotRunning; });
        auto message = process.readLine().trimmed();
        require(!message.isEmpty(), "guest terminated without response");
        return message;
    };
    auto click = [] {
        const auto list = QGuiApplication::topLevelWindows();
        require(list.size() == 1, "missing task window");
        for (auto kind : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(kind, {20, 20}, {20, 20}, Qt::LeftButton,
                              kind == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
            QGuiApplication::sendEvent(list.first(), &event);
        }
    };
    if (windows) {
        owner.enableContacts();
        auto* touch = QTest::createTouchDevice();
        auto tap = [&](QPoint at) {
            auto* window = QGuiApplication::topLevelWindows().first();
            auto gesture = QTest::touchEvent(window, touch, false);
            gesture.press(0, at, window).commit();
            gesture.release(0, at, window).commit();
        };
        auto reply = line().split(' ');
        require(reply.size() == 2 && reply[0] == "WAIT", "expected unconfirmed task");
        ViewId id = reply[1].toULongLong();
        waitFor([] {
            auto list = QGuiApplication::topLevelWindows();
            return list.size() == 1 && list.first()->isExposed();
        });
        click();
        tap({30, 40});
        require(input.empty() && owner.count() == 1 && !owner.bound(id) && !owner.lastAccepted(id),
                "unconfirmed frame or input accepted");
        process.write("b", 1);
        require(line() == "BOUND" && owner.bound(id) && owner.lastAccepted(id) == 1,
                "owner did not start bound window");
        click();
        tap({64, 80});
        require(line() == "TAP " + QByteArray::number(qulonglong(id)), "wrong contact target");
        require(input == std::set<TaskId>{914}, "input delivered to wrong task");
        QGuiApplication::topLevelWindows().first()->close();
        require(line() == "CLOSING" && owner.count() == 1, "close bypassed Android owner");
        process.write("c", 1);
        auto pair = line().split(' ');
        require(pair.size() == 3 && pair[0] == "PAIR" && owner.count() == 2, "concurrent launches");
        auto a = pair[1].toULongLong(), b = pair[2].toULongLong();
        require(a != b && owner.lastAccepted(a) && owner.lastAccepted(b) && !owner.bound(id),
                "independent frame sockets");
        process.write("p", 1);
        require(line() == "REVOKE" && owner.count() == 1 && owner.bound(a) && !owner.bound(b),
                "previous application window survived");
    } else {
        auto reply = line().split(' ');
        require(reply.size() == 3 && reply[0] == "OUTPUTS" && owner.count() == 2,
                "two independent descriptors expected");
        for (int i = 1; i <= 2; ++i) require(owner.lastAccepted(reply[i].toULongLong()) == 1,
                                             "missing output content");
    }
    owner.revoke();
    owner.revoke();
    require(endCount == 1 && !owner.count() && QGuiApplication::topLevelWindows().isEmpty(),
            "revoke failed");
    require(line() == "DONE", "guest did not see revocation");
    waitFor([&] { return process.state() == QProcess::NotRunning; });
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, "peer failed");
}

static QByteArray canvasLine(QProcess& process) {
    waitFor([&] { return process.canReadLine() || process.state() == QProcess::NotRunning; }, 11000);
    auto line = process.readLine().trimmed();
    require(!line.isEmpty(), "Android graphics process ended unexpectedly");
    return line;
}

static void finishCanvas(QProcess& process) {
    require(canvasLine(process) == "DONE", "guest did not see output revocation");
    waitFor([&] { return process.state() == QProcess::NotRunning; });
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
            "framework shutdown failed");
}

static void taskWindows() {
    QProcess process;
    int ends = 0;
    Supervisor owner(Fd{peer(process, 0, "tasks")}, Supervisor::Mode::windows, [&] { ++ends; });
    owner.enableContacts();
    auto pair = canvasLine(process).split(' ');
    require(pair.size() == 3 && pair[0] == "PAIR" && owner.count() == 2, "task pair");
    auto a = pair[1].toULongLong(), b = pair[2].toULongLong();
    require(a != b && owner.lastAccepted(a) && owner.lastAccepted(b), "missing task pixels");
    process.write("m", 1);
    require(canvasLine(process) == "MOVED" && owner.count() == 1 && owner.bound(a) && !owner.bound(b),
            "unexpected route after display change");
    waitFor([] {
        auto windows = QGuiApplication::topLevelWindows();
        return windows.size() == 1 && windows.first()->isExposed();
    });
    auto* window = QGuiApplication::topLevelWindows().first();
    auto tap = QTest::touchEvent(window, QTest::createTouchDevice(), false);
    tap.press(0, {42, 55}, window).commit();
    tap.release(0, {42, 55}, window).commit();
    require(canvasLine(process) == "GONE" && !owner.count() && !owner.bound(a), "task exit");
    owner.revoke();
    finishCanvas(process);
    require(ends == 1, "task session leak");
    std::cerr << "PASS Android 17 task windows, simulated display move, touch and removal\n";
}

static void canvasPixels() {
    using namespace uke::session::control;
    QProcess process;
    Fd session(peer(process, 0, "canvas"));
    auto command = [&](Action action) {
        pollfd state{session.value, POLLIN, 0};
        Command cmd;
        Fd unused;
        require(poll(&state, 1, 9000) == 1 && receive(session.value, cmd, unused) &&
                cmd.action == action && !cmd.request && !cmd.task, "expected display command");
        return cmd.view;
    };
    require(!command(Action::mappedOutputs), "wrong mode");
    int pair[2];
    require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0, "socketpair");
    Fd channel(pair[0]), guest(pair[1]);
    Packet route;
    route.view = 21;
    route.revision = 1;
    route.width = 181;
    route.height = 99;
    route.dpi = 320;
    route.milliHz = 120000;
    require(sendPacket(session.value, message(Action::secondaryOffer, route.view), guest.value), "offer");
    guest.reset();
    require(sendPacket(channel.value, route) && command(Action::bound) == route.view, "attach");
    pollfd ready{channel.value, POLLIN, 0};
    require(!poll(&ready, 1, 0), "early Canvas frame");
    require(sendPacket(session.value, message(Action::start, route.view)), "start drawing");
    for (int n = 1; n <= 2; ++n) {
        Packet p;
        Fd file;
        require(poll(&ready, 1, 5000) == 1 && receive(channel.value, p, file) &&
                p.kind == Kind::pixels && p.sameRoute(route) && p.serial == uint64_t(n) &&
                immutable(file.value, p.bytes()), "bad Canvas frame");
        uint32_t center = 0, corner = 0;
        off_t pos = 4 * (p.height / 2 * p.width + p.width / 2);
        require(pread(file.value, &corner, 4, 0) == 4 && corner == 0xff112337 &&
                pread(file.value, &center, 4, pos) == 4 && center == 0xff37acca,
                "Canvas pixels changed in transit");
        if (n == 1) {
            // Change dimensions before acknowledging the old buffer.
            route.revision++;
            route.width = 128;
            route.height = 201;
            require(sendPacket(channel.value, route), "resize");
        }
        p.kind = Kind::consumed;
        require(sendPacket(channel.value, p), "release Canvas buffer");
    }
    require(canvasLine(process) == "PAINTED 21", "missing resized frame acknowledgement");
    channel.reset();
    process.write("d", 1);
    require(canvasLine(process) == "RETIRED 21", "unplug during submit closed session");
    require(sendPacket(session.value, message(Action::retired, route.view)), "delayed withdrawal");
    process.write("w", 1);
    require(canvasLine(process) == "AWAKE", "missed compositor wake");
    session.reset();
    finishCanvas(process);
    std::cerr << "PASS Android 17 Canvas pixel samples, resize during flight and compositor wake\n";
}

static void canvasDisplays() {
    QProcess process;
    int ends = 0;
    Supervisor owner(Fd{peer(process, 0, "canvas")}, Supervisor::Mode::outputs, [&] { ++ends; });
    owner.enableContacts();
    auto view = [&](QByteArray kind) {
        auto fields = canvasLine(process).split(' ');
        require(fields.size() == 2 && fields[0] == kind && fields[1].toULongLong(), "output event");
        return fields[1].toULongLong();
    };
    quint64 home = 0;
    auto painted = [&] {
        auto fields = canvasLine(process).split(' ');
        require(fields.size() == 2 && (fields[0] == "HOME" || fields[0] == "PAINTED"),
                "missing display role");
        auto id = fields[1].toULongLong();
        if (fields[0] == "HOME") {
            require(!home, "duplicate primary display");
            home = id;
        }
        require(owner.bound(id) && owner.lastAccepted(id) == 1, "missing Wayland frame");
        return id;
    };
    auto a = painted(), b = painted();
    require(a != b && owner.count() == 2, "mirrored outputs");
    auto window = [](const QString& output) -> QWindow* {
        for (auto* w : QGuiApplication::topLevelWindows())
            if (w->screen()->name() == output && w->isExposed()) return w;
        return nullptr;
    };
    waitFor([&] { return window("Virtual-0") && window("Virtual-1"); });
    auto* screen = window("Virtual-0");
    auto* touch = QTest::createTouchDevice();
    auto gesture = QTest::touchEvent(screen, touch, false);
    gesture.press(0, {42, 55}, screen).press(1, {400, 120}, screen).commit();
    gesture.stationary(0).move(1, {410, 123}, screen).commit();
    gesture.release(0, {42, 55}, screen).stationary(1).commit();
    gesture.release(1, {410, 123}, screen).commit();
    auto touched = view("TOUCH");
    require(home && (home == touched) == (screen->screen() == QGuiApplication::primaryScreen()),
            "Android home on the wrong output");
    require(view(touched == home ? "HOME" : "PAINTED") == touched &&
            owner.lastAccepted(touched) == 2, "touch redraw");
    QPointingDevice pen("Test pen", 1, QInputDevice::DeviceType::Stylus,
                        QPointingDevice::PointerType::Pen, QInputDevice::Capability::Pressure, 1, 1);
    QTabletEvent press(QEvent::TabletPress, &pen, {16, 75}, {830, 243},
                       0.75, 13, -9, 0, 0, 0, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
    QGuiApplication::sendEvent(window("Virtual-1"), &press);
    auto stylus = view("PEN");
    require(stylus != touched && owner.lastAccepted(stylus) == 1, "crossed input routes");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.disable"}) == 0, "disable");
    require(view("CANCEL") == stylus, "pen not cancelled on display loss");
    auto gone = view("RETIRED");
    auto kept = gone == a ? b : a;
    require(gone == stylus && kept == touched && owner.count() == 1 && !owner.bound(gone) &&
            owner.bound(kept) && owner.lastAccepted(kept) == 2, "lost unrelated display");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.enable"}) == 0, "enable");
    auto fresh = painted();
    require(fresh > std::max(a, b) && owner.count() == 2 && owner.bound(kept), "stale display");
    require(home == kept && QProcess::execute("/usr/bin/kscreen-doctor",
            {"output.Virtual-0.disable"}) == 0, "remove primary");
    auto first = view("RETIRED"), second = view("RETIRED");
    require(first != second && std::min(first, second) == kept && std::max(first, second) == fresh,
            "stale primary mapping");
    home = 0;
    auto promoted = painted();
    require(promoted == home && promoted > fresh && owner.count() == 1 &&
            !owner.bound(kept) && !owner.bound(fresh), "secondary did not take over home");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-0.enable"}) == 0,
            "restore original screen");
    std::cerr << "PASS Android default display reassigned after primary unplug\n";
    owner.revoke();
    finishCanvas(process);
    require(ends == 1 && !owner.count() && QGuiApplication::topLevelWindows().isEmpty(),
            "logout leaked output");
    std::cerr << "PASS Android 17 Canvas to two Wayland outputs, unplug, reconnect and logout\n";
    std::cerr << "PASS Android MotionEvent, two fingers, redraw, pen pressure, tilt and cancellation\n";
}

static void refusedSessions() {
    using namespace uke::session::control;
    for (int scenario = -1; scenario < 9; ++scenario) {
        int fds[2];
        require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) == 0, "socketpair");
        Fd remote(fds[1]);
        bool ended = false;
        Supervisor owner(Fd{fds[0]}, Supervisor::Mode::windows, [&] { ended = true; });
        auto send = [&](Action kind, uint32_t request = 0) {
            require(sendPacket(remote.value, message(kind, 0, request)), "bad session send");
        };
        if (scenario == -1) send(Action::mappedOutputs);
        if (scenario == 0) send(Action::outputs);
        if (scenario == 1) send(Action::open, 1);
        if (scenario >= 2) {
            send(Action::windows);
            if (scenario == 2) send(Action::windows);
            if (scenario == 3) send(Action::open, 2);
            if (scenario >= 4) {
                send(Action::open, 1);
                waitFor([&] { return owner.count() == 1; });
                if (scenario == 4) send(Action::open, 1);
                if (scenario == 5) remote.reset();
                if (scenario >= 6) {
                    Command offer;
                    Fd channel;
                    require(receive(remote.value, offer, channel) && offer.action == Action::offer,
                            "missing test offer");
                    require(sendPacket(remote.value, message(Action::bound, offer.view,
                            scenario == 6 ? 2 : 1, 87)), "send binding");
                    if (scenario != 6) {
                        waitFor([&] { return owner.bound(offer.view); });
                        if (scenario == 7)
                            require(sendPacket(remote.value, message(Action::bound, offer.view, 1, 87)),
                                    "duplicate binding");
                        else remote.reset();
                    }
                    waitFor([&] { return ended; });
                    pollfd state{channel.value, POLLIN, 0};
                    require(poll(&state, 1, 0) == 1 && (state.revents & POLLHUP),
                            "dead owner left a usable frame endpoint");
                }
            }
        }
        waitFor([&] { return ended; });
        require(!owner.count() && QGuiApplication::topLevelWindows().isEmpty(), "failed session leaked views");
    }
}

int main(int argc, char** argv) try {
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    require(qEnvironmentVariable("WAYLAND_DISPLAY") == "uke-test" &&
            qEnvironmentVariable("UKE_SESSION_TEST") == "virtual" &&
            QGuiApplication::screens().size() == 2, "isolated KWin required");
    if (qEnvironmentVariableIsSet("UKE_SESSION_CANVAS")) {
        taskWindows();
        canvasPixels();
        canvasDisplays();
        return 0;
    }
    if (!qEnvironmentVariableIsSet("UKE_FRAME_ARM64")) inspectContacts();
    inspectPixels();
    std::map<ViewId, View> routes;
    std::set<ViewId> ended;
    Views views([&](Change change, const View& v) {
        if (change == Change::configure) routes[v.id] = v;
        if (change == Change::retire) routes.erase(v.id);
    });
    auto lost = [&](ViewId id) { ended.insert(id); };
    auto ready = [&] {
        if (routes.size() != 2) return false;
        for (auto* window : app.topLevelWindows()) if (!window->isExposed()) return false;
        return true;
    };
    views.showDisplays();
    waitFor(ready);
    auto a = routes.begin()->second, b = routes.rbegin()->second;
    require(a.output != b.output, "outputs collapsed");
    {
        QProcess left, right;
        FrameChannel first(Fd{peer(left, 1)}, views, a, lost);
        FrameChannel second(Fd{peer(right, 1)}, views, b, lost);
        finish(left, 1);
        finish(right, 1);
        waitFor([&] { return ended.contains(a.id) && ended.contains(b.id); });
        require(first.lastAccepted() == 1 && second.lastAccepted() == 1, "missing display frame");
    }
    // This low-level peer accepts exactly two configurations. Isolate the
    // resize from a compositor-driven screen migration (a third revision).
    // Presentation and the display supervisor handle dynamic outputs below.
    views.clear();
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.disable"}) == 0,
            "isolate resize");
    waitFor([&] { return app.screens().size() == 1; });
    auto id = views.showTask(23, "Task", {400, 240});
    views.showTask(47, "Other", {200, 220});
    waitFor(ready);
    auto old = routes.at(id);
    for (int i = 0; i < 6; ++i) badFrame(views, old, i);
    QProcess task;
    FrameChannel channel(Fd{peer(task, 2)}, views, old, lost);
    waitFor([&] { return channel.lastAccepted() == 1; });
    for (auto* window : app.topLevelWindows()) if (window->title() == "Task") window->resize(512, 320);
    waitFor([&] { return routes.at(id).pixels == QSize(512, 320); });
    require(!channel.configure(old) && !channel.configure(routes.rbegin()->second) &&
            channel.configure(routes.at(id)), "revision or task check failed");
    finish(task, 2);
    waitFor([&] { return ended.contains(id); });
    require(channel.lastAccepted() == 2, "missing resized frame");
    views.clear();
    require(routes.empty(), "leaked routes");
    require(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.enable"}) == 0,
            "restore second output");
    waitFor([&] { return app.screens().size() == 2; });
    lifetime();
    if (!qEnvironmentVariableIsSet("UKE_FRAME_ARM64")) {
        sessionCycle(Supervisor::Mode::windows);
        sessionCycle(Supervisor::Mode::outputs);
        refusedSessions();
        std::cerr << "PASS session supervisor, placement, input gate, close handshake and revocation "
                  << (qEnvironmentVariableIsSet("UKE_SESSION_ART") ? "on ART" : "on JVM") << "\n";
    }
    std::cerr << "PASS " << (qEnvironmentVariableIsSet("UKE_FRAME_ARM64") ? "ARM64" : "Java/JNI")
              << ", sealed pixels, two Wayland outputs, task resize, invalid frames and disconnect\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
