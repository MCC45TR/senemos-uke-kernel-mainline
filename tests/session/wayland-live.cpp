// SPDX-License-Identifier: MIT
#include "../../boot/session/views.hpp"
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QtTest/qtesttouch.h>
#include <iostream>
#include <set>
#include <vector>

using namespace uke::session;

static void verify(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static void waitFor(auto condition) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000) {
        QGuiApplication::processEvents();
        if (condition()) return;
        QThread::msleep(10);
    }
    for (auto* w : QGuiApplication::topLevelWindows())
        std::cerr << "window " << w->title().toStdString() << " " << w->screen()->name().toStdString() << " " << w->isExposed() << "\n";
    throw std::runtime_error("timed out waiting for compositor");
}

static bool exposed(int count) {
    const auto windows = QGuiApplication::topLevelWindows();
    if (windows.size() != count) return false;
    for (const auto* window : windows) if (!window->isExposed()) return false;
    return true;
}

static QImage frame(const View& target) {
    QImage image(target.pixels, QImage::Format_RGB32);
    image.fill(target.id % 2 ? Qt::blue : Qt::red);
    return image;
}

int main(int argc, char** argv) try {
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    verify(qEnvironmentVariable("WAYLAND_DISPLAY") == "uke-test" &&
           qEnvironmentVariable("UKE_SESSION_TEST") == "virtual" &&
           QGuiApplication::screens().size() == 2, "use the isolated KWin test");
    std::map<ViewId, View> live;
    std::set<ViewId> closing;
    std::vector<std::pair<View, Pointer>> inputs;
    Views views([&](Change event, const View& v) {
        if (event == Change::retire) live.erase(v.id);
        else if (event == Change::closeRequested) closing.insert(v.id);
        else live[v.id] = v;
    }, [&](const View& v, const Pointer& p) { inputs.emplace_back(v, p); });
    auto displays = [&] {
        if (live.size() != 2 || !exposed(2)) return false;
        std::set<QString> seen;
        for (const auto& [id, v] : live) {
            if (v.task || v.pixels != QSize(960, 600) || v.milliHz <= 0) return false;
            seen.insert(v.output);
        }
        return seen == std::set<QString>{"Virtual-0", "Virtual-1"};
    };
    views.showDisplays();
    waitFor(displays);
    View external{};
    for (const auto& [id, v] : live) {
        verify(views.submit(v, frame(v), Content::publicFrame), "display frame refused");
        if (v.output == "Virtual-1") external = v;
    }
    for (int n = 0; n < 8; ++n) {
        QGuiApplication::processEvents();
        QThread::msleep(10);
    }
    verify(displays(), "both windows reached the same output");
    auto* touch = QTest::createTouchDevice();
    for (auto* w : QGuiApplication::topLevelWindows()) {
        if (w->screen()->name() != external.output) continue;
        QTest::touchEvent(w, touch).press(0, {42, 55}, w).press(1, {400, 120}, w).commit();
    }
    verify(!inputs.empty() && inputs.back().first == external, "touch on wrong display");
    const auto fingers = inputs.back().second;
    verify(fingers.kind == QEvent::TouchBegin && fingers.points.size() == 2 &&
           fingers.points[0].pixels == QPointF(42, 55) && fingers.points[1].pixels == QPointF(400, 120),
           "two local touch positions expected");
    std::cerr << "two independent full-screen outputs\n";
    verify(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.disable"}) == 0, "disable");
    waitFor([&] { return live.size() == 1 && exposed(1) && !live.contains(external.id); });
    verify(!views.submit(external, frame(external), Content::publicFrame), "detached route accepted");
    verify(inputs.back().first == external && inputs.back().second.kind == QEvent::TouchCancel,
           "display disconnected with active touch");
    verify(QProcess::execute("/usr/bin/kscreen-doctor", {"output.Virtual-1.enable"}) == 0, "enable");
    waitFor(displays);
    verify(!live.contains(external.id), "stale route reused");
    std::cerr << "display detached and reattached\n";
    auto first = views.showTask(17, "A", {480, 320});
    auto second = views.showTask(29, "B", {400, 240});
    verify(first == views.showTask(17, "A", {480, 320}) && first != second, "duplicate task");
    waitFor([&] { return live.size() == 2 && exposed(2) && live.at(first).task == 17 && live.at(second).task == 29; });
    auto old = live.at(first);
    QPointingDevice pen("Test pen", 1, QInputDevice::DeviceType::Stylus,
                        QPointingDevice::PointerType::Pen, QInputDevice::Capability::Pressure, 1, 1);
    for (auto* window : QGuiApplication::topLevelWindows()) {
        if (window->title() != "A") continue;
        QTabletEvent press(QEvent::TabletPress, &pen, {16, 75}, {830, 243},
                           0.75, 13, -9, 0, 0, 0, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
        QGuiApplication::sendEvent(window, &press);
    }
    const auto stylus = inputs.back().second;
    verify(inputs.back().first == old && stylus.tool == QPointingDevice::PointerType::Pen &&
           stylus.points.size() == 1 && stylus.points.front().pixels == QPointF(16, 75) &&
           stylus.points.front().pressure == 0.75 && stylus.tilt == QPointF(13, -9),
           "wrong pen target, position, pressure or tilt");
    verify(views.submit(old, frame(old), Content::publicFrame), "task frame refused");
    verify(!views.submit(old, frame(old), Content::protectedFrame), "protected frame allowed");
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->title() == "A") window->resize(500, 300);
    waitFor([&] { return live.at(first).pixels == QSize(500, 300); });
    verify(inputs.back().first == old && inputs.back().second.kind == QEvent::TouchCancel,
           "pen remained down across resize");
    verify(!views.submit(old, frame(old), Content::publicFrame), "old frame allowed");
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->title() == "A") window->resize(480, 320);
    waitFor([&] { return live.at(first).pixels == old.pixels; });
    verify(!views.submit(old, frame(old), Content::publicFrame), "reused old revision");
    const auto current = live.at(first);
    verify(views.submit(current, frame(current), Content::publicFrame), "new revision refused");
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->title() == "B") window->close();
    waitFor([&] { return closing.contains(second); });
    verify(exposed(2), "close bypassed producer");
    views.removeTask(29);
    waitFor([&] { return live.size() == 1 && exposed(1); });
    views.showDisplays();
    waitFor(displays);
    verify(!views.submit(old, frame(old), Content::publicFrame), "retired task accepted");
    views.clear();
    verify(live.empty() && exposed(0), "window leaked");
    std::cerr << "PASS independent outputs, hotplug, touch, pen, task ownership, resize, close and teardown\n";
    return 0;
} catch (const std::exception& err) {
    std::cerr << "FAIL " << err.what() << '\n';
    return 1;
}
