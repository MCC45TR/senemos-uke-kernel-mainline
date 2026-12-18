// SPDX-License-Identifier: MIT
// Private PC test only. Three real processes in nested Linux namespaces.
#include "../../boot/session/window-handoff.hpp"
#include "../../boot/session/android/zygote-server.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <cstdio>
#include <cstdlib>
#include <sys/mount.h>
#include <sys/wait.h>

using namespace uke::session;

static void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Zygote fixture failed at %d (errno %d)\n", line, errno);
        std::exit(1);
    }
}
#define CHECK(x) check((x), __LINE__)

static void specialize(char mode, int writeEnd) {
    const gid_t group = mode == 'G' ? 1001 : 1000;
    const uid_t user = mode == 'U' ? 1001 : 1000;
    CHECK(!setresgid(group, group, group) && !setresuid(user, user, user));
    if (mode != 'W' && mode != 'T' && mode != 'X') {
        frames::Fd signal(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        strcpy(address.sun_path, "/dev/uke-host/ready");
        CHECK(!connect(signal.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)));
    }
    CHECK(write(writeEnd, "R", 1) == 1);
    if (mode == 'D') _exit(0);
    for (;;) pause();
}

static pid_t spawn(char mode) {
    int ready[2], gate[2];
    CHECK(!pipe2(ready, O_CLOEXEC) && !pipe2(gate, O_CLOEXEC));
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        close(ready[0]);
        close(gate[1]);
        char start;
        CHECK(read(gate[0], &start, 1) == 1 && start == 'S');
        close(gate[0]);
        specialize(mode, ready[1]);
    }
    close(ready[1]);
    close(gate[0]);
    if (mode == 'E') CHECK(reportSystemServer(child));
    CHECK(write(gate[1], "S", 1) == 1);
    close(gate[1]);
    char byte;
    CHECK(read(ready[0], &byte, 1) == 1 && byte == 'R');
    close(ready[0]);
    return child;
}

// Only expose the selected test binary, static emulator, guest runtime
// and registration socket to the Bionic fixture. Use its own linkerconfig.
static void androidParent(char** android, int notify) {
    CHECK(android && !fcntl(notify, F_SETFD, 0));
    const auto fd = QByteArray::number(notify);
    const QByteArray root(android[1]);
    CHECK(!mkdir("/dev/test", 0755) && !chdir("/dev/test"));
    auto bind = [](const QByteArray& source, const char* target, bool directory) {
        if (directory) CHECK(!mkdir(target, 0755));
        else CHECK(!close(open(target, O_WRONLY | O_CREAT | O_EXCL, 0600)));
        CHECK(!mount(source.constData(), target, nullptr, MS_BIND, nullptr));
        CHECK(!mount(nullptr, target, nullptr, MS_REMOUNT | MS_BIND | MS_RDONLY |
                     MS_NOSUID | MS_NODEV, nullptr));
    };
    CHECK(!mkdir("dev", 0755) && !mkdir("dev/uke-host", 0755));
    CHECK(!mkdir("data", 0755) && !mkdir("data/local", 0755) &&
          !mkdir("data/dalvik-cache", 0700) && !chown("data/dalvik-cache", 1000, 1000));
    CHECK(!mkdir("tmp", 0700) && !chown("tmp", 1000, 1000));
    bind("/dev/uke-host/zygote", "dev/uke-host/zygote", false);
    bind("/dev/uke-host/ready", "dev/uke-host/ready", false);
    bind("/dev/uke-host/request", "dev/uke-host/request", false);
    bind(root + "/abi", "dev/__properties__", false);
    bind("/proc", "proc", true);
    bind(root + "/apex", "apex", true);
    bind(root + "/generated", "linkerconfig", true);
    bind(root + "/system", "system", true);
    bind(root + "/app", "data/local/tmp", true);
    bind(android[0], "qemu", false);
    bind(android[2], "zygote-test", false);
    CHECK(!chroot(".") && !chdir("/"));
    execl("/qemu", "/qemu", "/zygote-test", fd.constData(), nullptr);
    _exit(126);
}

static int guest(const char* socket, int control, char mode, char** android) {
    CHECK(getpid() == 1 && !getuid() && !getgid() && frames::endpoint(control));
    CHECK(!mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr));
    CHECK(!mount("tmpfs", "/dev", "tmpfs", MS_NODEV | MS_NOSUID | MS_NOEXEC, "size=64m"));
    umask(0022);
    CHECK(!mkdir("/dev/uke-host", 0755));
    for (const char* file : {"zygote", "ready", "request"}) {
        const auto path = QByteArray("/dev/uke-host/") + file;
        const auto source = QFile::encodeName(QFileInfo(socket).absolutePath()) + "/" + file;
        CHECK(!close(open(path, O_WRONLY | O_CREAT | O_EXCL, 0600)));
        CHECK(!mount(source, path, nullptr, MS_BIND, nullptr));
        CHECK(!mount(nullptr, path, nullptr, MS_REMOUNT | MS_BIND | MS_RDONLY |
                     MS_NOSUID | MS_NOEXEC | MS_NODEV, nullptr));
    }
    int sent[2];
    CHECK(!pipe2(sent, O_CLOEXEC));
    const pid_t sibling = mode == 'S' ? spawn(mode) : -1;
    const pid_t parent = fork();
    CHECK(parent >= 0);
    if (parent == 0) {
        close(control);
        close(sent[0]);
        if (mode == 'A') androidParent(android, sent[1]);
        const pid_t child = sibling > 0 ? sibling : spawn(mode);
        CHECK(!reportSystemServer(0) && !reportSystemServer(1));
        if (mode != 'E' && mode != 'R') CHECK(reportSystemServer(child));
        if (mode == 'W') spawn('Y');
        if (mode == 'D') CHECK(waitpid(child, nullptr, 0) == child);
        CHECK(write(sent[1], "Z", 1) == 1);
        for (;;) pause();
    }
    close(sent[1]);
    char byte;
    CHECK(read(sent[0], &byte, 1) == 1 && byte == 'Z');
    frames::Fd init(pidfd_open(getpid(), 0));
    CHECK(init.value >= 0 &&
          frames::sendPacket(control, WindowTicket{0x33574b55, 0, 1}, init.value));
    // Exiting PID 1 reaps the entire private PID namespace.
    CHECK(read(control, &byte, 1) == 1 && byte == 'Q');
    return 0;
}

int main(int argc, char** argv) {
    if ((argc == 5 || argc == 8) && QString(argv[1]) == "--guest")
        return guest(argv[2], QByteArray(argv[3]).toInt(), argv[4][0], argc == 8 ? argv + 5 : nullptr);
    QCoreApplication app(argc, argv);
    CHECK((argc == 3 || argc == 6) && getuid() && getgid());
    const MappedSystem mapping{QByteArray(argv[1]).toUInt(), QByteArray(argv[2]).toUInt()};
    CHECK(mapping.valid() && mapping.uid != getuid() && mapping.gid != getgid());
    for (char mode : std::string(argc == 6 ? "IUGSDWRTXYEA" : "IUGSDWRTXYE")) {
        WindowSignal runtime(QStringLiteral("PenguinOS-17"), mapping);
        const QString path = runtime.prepareZygote();
        const QString readyPath = runtime.readyPath();
        CHECK(!path.isEmpty() && !readyPath.isEmpty() && runtime.prepareZygote().isEmpty());
        int pair[2];
        CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
        frames::Fd host(pair[0]), remote(pair[1]), init;
        QProcess ns;
        ns.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        ns.setChildProcessModifier([fd = remote.value] {
            if (fcntl(fd, F_SETFD, 0) < 0) _exit(126);
        });
        QStringList args{"--map-root-user", "--map-auto", "--mount",
                 "--pid", "--ipc", "--net", "--uts", "--fork", "--kill-child",
                 "--mount-proc", "--propagation", "private", "--", app.applicationFilePath(),
                 "--guest", path, QString::number(remote.value), QString(QChar(mode))};
        if (mode == 'A') args.append(app.arguments().mid(3));
        ns.start("/usr/bin/unshare", args);
        CHECK(ns.waitForStarted(2000));
        remote.reset();
        pollfd incoming{host.value, POLLIN, 0};
        WindowTicket ready;
        CHECK(poll(&incoming, 1, 5000) == 1 && frames::receive(host.value, ready, init));
        frames::Fd unrelated(pidfd_open(getpid(), 0));
        int calls = 0;
        bool granted = false;
        auto report = [&](bool ok) { ++calls; granted = ok; };
        CHECK(runtime.waitForBoot(mode == 'I' ? unrelated.value : init.value, report,
                                  mode == 'T' ? 150 : 15000));
        CHECK(!runtime.waitForBoot(init.value, report));
        QElapsedTimer elapsed;
        elapsed.start();
        if (mode == 'X') CHECK(write(host.value, "Q", 1) == 1);
        if (mode == 'A') {
            CHECK(ns.write("b", 1) == 1 && ns.waitForBytesWritten(2000));
            CHECK(ns.waitForReadyRead(10000) && ns.readLine() == "BEFORE_BOOT\n");
            for (int i = 0; i < 20; ++i) {
                app.processEvents();
                QThread::msleep(5);
            }
            CHECK(!calls && ns.write("y", 1) == 1 && ns.waitForBytesWritten(2000));
        }
        while (!calls && elapsed.elapsed() < (mode == 'A' ? 16500 : 3000)) {
            app.processEvents();
            QThread::msleep(2);
        }
        CHECK(calls == 1 && granted == (mode == 'Y' || mode == 'E' || mode == 'A'));
        if (mode == 'T') CHECK(elapsed.elapsed() >= 145);
        CHECK(!QFile::exists(path) && !QFile::exists(readyPath) && !runtime.waitForBoot(init.value, report) &&
              !runtime.pinServer(init.value) && runtime.prepareZygote().isEmpty());
        if (mode != 'X') CHECK(write(host.value, "Q", 1) == 1);
        CHECK((ns.state() == QProcess::NotRunning || ns.waitForFinished(4000)) &&
              ns.exitStatus() == QProcess::NormalExit && ns.exitCode() == 0);
        pollfd dead{init.value, POLLIN, 0};
        CHECK(poll(&dead, 1, 1000) == 1);
        app.processEvents();
        CHECK(calls == 1);
    }
    std::puts("PASS Zygote child across PID and user namespaces, wrong init, UID, GID, sibling, exit and reuse");
    std::puts("PASS child pin sent before and after Android credential change");
    std::puts("PASS wrong ready peer, missing Zygote, boot timeout and init loss");
    if (argc == 6) std::puts("PASS ARM64 Bionic parent and Android 17 ART service signalled Fedora only after boot");
}
