// SPDX-License-Identifier: MIT
#include "frontend.hpp"
#include <cstdio>
#include <string_view>

using namespace uke::session;

int main(int argc, char** argv) try {
    if (argc != 2) return 64;
    std::string_view arg(argv[1]);
    if (arg == "--version") {
        std::puts("uke-android-session 0.2.0");
        return 0;
    }
    if (arg != "--windows" && arg != "--outputs") return 64;
    if (!getuid() || getuid() != geteuid() || getgid() != getegid()) return 77;
    frames::Fd channel(3);
    if (!privateChannel(channel.value)) return 77;
    auto mode = arg == "--windows" ? Supervisor::Mode::windows : Supervisor::Mode::outputs;
    argc = 1;
    argv[1] = nullptr;
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (app.platformName() != "wayland") return 69;
    auto bus = QDBusConnection::connectToBus("unix:path=/run/dbus/system_bus_socket", "uke-login");
    if (!bus.isConnected()) return 69;
    Frontend frontend(bus, std::move(channel), mode, [] { QCoreApplication::quit(); });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&] { frontend.close(); });
    return app.exec();
} catch (const std::exception& error) {
    std::fprintf(stderr, "uke-android-session: %s\n", error.what());
    return 1;
}
