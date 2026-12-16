// SPDX-License-Identifier: MIT
#include "../../boot/session/presentation.hpp"
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <iostream>
#include <poll.h>

using namespace uke::session;
using namespace uke::session::frames;

static void require(bool ok, const char* failure) {
    if (!ok) throw std::runtime_error(failure);
}
static void waitFor(auto test) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 6000) {
        QGuiApplication::processEvents();
        if (test()) return;
        QThread::msleep(5);
    }
    throw std::runtime_error("timeout");
}
static int peer(QProcess& process, int rounds) {
    int fds[2];
    require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) == 0, "socketpair");
    Fd remote(fds[1]);
    process.setChildProcessModifier([fd = remote.value] {
        if (fcntl(fd, F_SETFD, 0) < 0) _exit(2);
    });
    const QString dir = QCoreApplication::applicationDirPath();
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QStringList args{QString::number(remote.value), QString::number(rounds)};
    if (qEnvironmentVariableIsSet("UKE_FRAME_ARM64")) {
        process.start(qEnvironmentVariable("UKE_FRAME_ARM64"), args);
    } else {
        process.start(qEnvironmentVariable("JAVA_HOME") + "/bin/java",
                      QStringList{"-Djava.library.path=" + dir, "-cp", dir,
                                  "org.senemos.session.FramePeer"} + args);
    }
    require(process.waitForStarted(3000), "start Java peer");
    return fds[0];
}
static void finish(QProcess& process, int rounds) {
    waitFor([&] { return process.state() == QProcess::NotRunning; });
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 &&
            process.readAllStandardOutput().trimmed() == "ACK " + QByteArray::number(rounds),
            "peer exited without acknowledgements");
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

int main(int argc, char** argv) try {
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    require(qEnvironmentVariable("WAYLAND_DISPLAY") == "uke-test" &&
            qEnvironmentVariable("UKE_SESSION_TEST") == "virtual" &&
            QGuiApplication::screens().size() == 2, "isolated KWin required");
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
    lifetime();
    std::cerr << "PASS " << (qEnvironmentVariableIsSet("UKE_FRAME_ARM64") ? "ARM64" : "Java/JNI")
              << ", sealed pixels, two Wayland outputs, task resize, invalid frames and disconnect\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
