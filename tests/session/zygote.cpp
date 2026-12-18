// SPDX-License-Identifier: MIT
// Private PC test only. Three real processes in nested Linux namespaces.
#include "../../boot/session/window-handoff.hpp"
#include "../../boot/session/boot-files.hpp"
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
    const gid_t group = mode == 'G' || mode == 'F' ? 1001 : 1000;
    const uid_t user = mode == 'U' ? 1001 : 1000;
    CHECK(!setresgid(group, mode == 'G' ? 1000 : group, group) && !setresuid(user, user, user));
    if (mode != 'W' && mode != 'T' && mode != 'X') {
        frames::Fd signal(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        strcpy(address.sun_path, "/dev/uke-host/ready");
        const int status = connect(signal.value, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        CHECK(mode == 'F' ? status < 0 && errno == EACCES : status == 0);
    }
    CHECK(write(writeEnd, "R", 1) == 1);
    if (mode == 'D') _exit(0);
    if (mode == 'Y' || mode == 'E') {
        for (unsigned char i = 1; i <= 2; ++i) {
            unsigned char start;
            CHECK(read(STDIN_FILENO, &start, 1) == 1 && start == i);
            frames::Fd request(open("/dev/uke-host/request", O_RDONLY | O_CLOEXEC));
            WindowTicket ticket, reply;
            CHECK(read(request.value, &ticket, sizeof(ticket)) == sizeof(ticket) &&
                  ticket.valid() && ticket.serial == i && !ticket.androidUser);
            frames::Fd client(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0)), endpoint;
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            strcpy(address.sun_path, "/dev/uke-host/windows");
            CHECK(!connect(client.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) &&
                  send(client.value, &ticket, sizeof(ticket), MSG_NOSIGNAL) == sizeof(ticket));
            pollfd wake{client.value, POLLIN, 0};
            CHECK(poll(&wake, 1, 3000) == 1 && frames::receive(client.value, reply, endpoint) &&
                  !memcmp(&ticket, &reply, sizeof(ticket)) && write(endpoint.value, &i, 1) == 1);
            endpoint.reset();
            client.reset();
            CHECK(dprintf(STDOUT_FILENO, "RELEASED %u\n", unsigned(i)) > 0);
        }
    }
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

// Enter the isolated Bionic PID 1 before attaching the four mount FDs.
static void androidInit(char** android, int notify) {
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
    CHECK(!mkdir("dev", 0755));
    CHECK(!mkdir("data", 0755) && !mkdir("data/local", 0755) &&
          !mkdir("data/dalvik-cache", 0700) && !chown("data/dalvik-cache", 1000, 1000));
    CHECK(!mkdir("tmp", 0700) && !chown("tmp", 1000, 1000));
    bind(root + "/abi", "dev/__properties__", false);
    bind("/proc", "proc", true);
    bind(root + "/apex", "apex", true);
    bind(root + "/generated", "linkerconfig", true);
    bind(root + "/system", "system", true);
    bind(root + "/app", "data/local/tmp", true);
    bind(android[0], "qemu", false);
    bind(android[2], "zygote-test", false);
    CHECK(!chroot(".") && !chdir("/"));
    frames::Fd init(pidfd_open(getpid(), 0));
    CHECK(init.value >= 0 &&
          frames::sendPacket(notify, WindowTicket{0x34574b55, 0, 1}, init.value));
    execl("/qemu", "/qemu", "/zygote-test", fd.constData(), nullptr);
    _exit(126);
}

static int guest(int control, char mode, char** android) {
    CHECK(getpid() == 1 && !getuid() && !getgid() && frames::endpoint(control));
    CHECK(!mount("tmpfs", "/dev", "tmpfs", MS_NODEV | MS_NOSUID | MS_NOEXEC, "size=64m,mode=0755"));
    umask(0022);
    if (mode == 'A') androidInit(android, control);
    if (mode == 'M' || mode == 'P' || mode == 'H' || mode == 'O' || mode == 'L' || mode == 'C') {
        if (mode == 'M') CHECK(!close(hosted::first + 2));
        if (mode == 'L') CHECK(!close(hosted::first + 3));
        if (mode == 'C') CHECK(dup2(hosted::first + 1, hosted::first + 3) == hosted::first + 3);
        if (mode == 'P') CHECK(dup2(hosted::first + 1, hosted::first) == hosted::first);
        if (mode == 'O') CHECK(!mkdir("/dev/uke-host", 0700));
        CHECK(!hosted::attachBootFiles());
        CHECK(access("/dev/uke-host/request", F_OK) < 0 && errno == ENOENT);
        return 0;
    }
    CHECK(hosted::attachBootFiles());
    for (int i = 0; i < hosted::count; ++i)
        CHECK(fcntl(hosted::first + i, F_GETFD) < 0 && errno == EBADF);
    struct stat directory{};
    CHECK(!stat("/dev/uke-host", &directory) && directory.st_gid == 1000 &&
          directory.st_uid == 0 && directory.st_mode == (S_IFDIR | 0750));
    CHECK(open("/dev/uke-host/request", O_WRONLY | O_CLOEXEC) < 0 && errno == EROFS);
    int sent[2];
    CHECK(!pipe2(sent, O_CLOEXEC));
    const pid_t sibling = mode == 'S' ? spawn(mode) : -1;
    const pid_t parent = fork();
    CHECK(parent >= 0);
    if (parent == 0) {
        close(control);
        close(sent[0]);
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
          frames::sendPacket(control, WindowTicket{0x34574b55, 0, 1}, init.value));
    // Exiting PID 1 reaps the entire private PID namespace.
    CHECK(read(control, &byte, 1) == 1 && byte == 'Q');
    return 0;
}

// Supply two test tickets in place of the GUI. Exercise the actual
// authenticated listener with a native peer without changing mounts or PID.
static void renew(WindowSignal& runtime, QProcess& ns) {
    struct stat previous{};
    for (unsigned char i = 1; i <= 2; ++i) {
        WindowHandoff handoff(&runtime);
        struct stat current{};
        CHECK(handoff.descriptor() >= 0 && !fstat(handoff.descriptor(), &current));
        CHECK(i == 1 || (current.st_dev == previous.st_dev && current.st_ino == previous.st_ino));
        previous = current;
        WindowTicket ticket{0x34574b55, 0, i};
        QFile request(runtime.path());
        CHECK(request.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
              request.write(reinterpret_cast<const char*>(&ticket), sizeof(ticket)) == sizeof(ticket));
        request.close();
        CHECK(ns.write(reinterpret_cast<const char*>(&i), 1) == 1 && ns.waitForBytesWritten(2000));
        pollfd wake{handoff.descriptor(), POLLIN, 0};
        CHECK(poll(&wake, 1, 5000) == 1 && handoff.acceptPeer(runtime));
        wake = {handoff.peer(), POLLIN, 0};
        CHECK(poll(&wake, 1, 5000) == 1);
        auto channel = handoff.takePeer(runtime, ticket);
        CHECK(channel.value >= 0 && handoff.takePeer(runtime, ticket).value < 0);
        int sockets[2];
        CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets));
        frames::Fd host(sockets[0]), offered(sockets[1]);
        CHECK(frames::sendPacket(channel.value, ticket, offered.value));
        offered.reset();
        wake = {host.value, POLLIN, 0};
        unsigned char reply;
        CHECK(poll(&wake, 1, 5000) == 1 && read(host.value, &reply, 1) == 1 && reply == i);
        CHECK((ns.canReadLine() || ns.waitForReadyRead(5000)) &&
              ns.readLine() == "RELEASED " + QByteArray::number(i) + "\n");
        CHECK(poll(&wake, 1, 1000) == 1 && read(host.value, &reply, 1) == 0);
    }
}

int main(int argc, char** argv) {
    if ((argc == 5 || argc == 8) && QString(argv[1]) == "--guest") {
        CHECK(hosted::sessionInit() && !mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr));
        if (argv[4][0] == 'B') {
            CHECK(!hosted::prepareBootFiles(argv[2]));
            return 0;
        }
        if (argv[4][0] != 'H') CHECK(hosted::prepareBootFiles(argv[2]));
        // Cover a real exec without handing the host directory name to init.
        argv[1] = const_cast<char*>("--first-stage");
        argv[2] = const_cast<char*>("--uke-hosted");
        execv(argv[0], argv);
        return 126;
    }
    if ((argc == 5 || argc == 8) && QString(argv[1]) == "--first-stage" &&
            QString(argv[2]) == "--uke-hosted")
        return guest(QByteArray(argv[3]).toInt(), argv[4][0], argc == 8 ? argv + 5 : nullptr);
    QCoreApplication app(argc, argv);
    CHECK((argc == 3 || argc == 6) && getuid() && getgid());
    const MappedSystem mapping{QByteArray(argv[1]).toUInt(), QByteArray(argv[2]).toUInt()};
    CHECK(mapping.valid() && mapping.uid != getuid() && mapping.gid != getgid());
    const std::string badMounts = "BMPHOLC";
    for (char mode : badMounts + (argc == 6 ? "IUGFSDWRTXYEA" : "IUGFSDWRTXYE")) {
        WindowSignal runtime(QStringLiteral("PenguinOS-17"), mapping);
        const QString path = runtime.prepareZygote();
        const QString readyPath = runtime.readyPath();
        CHECK(!path.isEmpty() && !readyPath.isEmpty() && runtime.prepareZygote().isEmpty());
        const auto directory = QFileInfo(path).absolutePath();
        CHECK(WindowHandoff(&runtime).descriptor() < 0);
        hosted::BootFiles pins;
        CHECK(pins.pin(QFile::encodeName(directory)) && !pins.pin(QFile::encodeName(directory)));
        if (mode == 'B') {
            CHECK(QFile::rename(runtime.path(), runtime.path() + ".old"));
            const int replacement = open(QFile::encodeName(runtime.path()).constData(),
                                         O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
            CHECK(replacement >= 0 && !fchmod(replacement, 0644) && !close(replacement));
        }
        int pair[2];
        CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
        frames::Fd host(pair[0]), remote(pair[1]), init;
        QProcess ns;
        ns.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        ns.setChildProcessModifier([&pins, fd = remote.value] {
            if (!pins.exportToChild() || fcntl(fd, F_SETFD, 0) < 0) _exit(126);
        });
        QStringList args{"--map-root-user", "--map-auto", "--mount",
                 "--pid", "--ipc", "--net", "--uts", "--fork", "--kill-child",
                 "--mount-proc", "--propagation", "private", "--", app.applicationFilePath(),
                 "--guest", directory, QString::number(remote.value), QString(QChar(mode))};
        if (mode == 'A') args.append(app.arguments().mid(3));
        ns.start("/usr/bin/unshare", args);
        CHECK(ns.waitForStarted(2000));
        remote.reset();
        if (badMounts.find(mode) != std::string::npos) {
            CHECK(ns.waitForFinished(5000) && ns.exitStatus() == QProcess::NormalExit && !ns.exitCode());
            continue;
        }
        pollfd incoming{host.value, POLLIN, 0};
        WindowTicket ready;
        CHECK(poll(&incoming, 1, 5000) == 1 && frames::receive(host.value, ready, init));
        frames::Fd unrelated(pidfd_open(getpid(), 0));
        int calls = 0;
        bool granted = false;
        auto report = [&](bool ok) { ++calls; granted = ok; };
        CHECK(runtime.waitForBoot(mode == 'I' ? unrelated.value : init.value, report,
                                  mode == 'T' || mode == 'F' ? 150 : 15000));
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
        if (mode == 'Y' || mode == 'E') renew(runtime, ns);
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
    std::puts("PASS four pinned, restricted guest mounts after exec and fresh /dev");
    std::puts("PASS substitute inode, missing handle, wrong role, unprotected FD and occupied target rejected");
    std::puts("PASS missing window listener and duplicate readiness socket rejected");
    if (argc == 6) std::puts("PASS ARM64 Bionic PID 1 mounts, Zygote parent and Android 17 ART readiness");
    std::puts("PASS two native grants, separate endpoints, EOF and reuse of the same mounted listener");
}
