// SPDX-License-Identifier: MIT
// Private diskless VM only. Optional bounded second-stage init diagnostic.
#include "../../boot/session/rom-guest.hpp"
#include "../../boot/session/rom-apex.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <sys/reboot.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/un.h>

using namespace uke::session;
static void check(bool ok, const char* what) {
    if (!ok) throw std::system_error(errno, std::generic_category(), what);
}
static std::string readFile(const std::string& path) {
    std::ifstream source(path);
    check(source.good(), path.c_str());
    return {std::istreambuf_iterator<char>(source), {}};
}

static void readPackage(const char* role, const char* name) {
    const auto path = std::string("/android/") + role + "/priv-app/" + name + "/" + name + ".apk";
    frames::Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    struct stat st{};
    check(fd.value >= 0 && !fstat(fd.value, &st) && S_ISREG(st.st_mode) &&
          st.st_size >= 4 && st.st_size <= (512 << 20), path.c_str());
    std::array<char, 131072> buffer;
    off_t total = 0;
    for (;;) {
        const auto n = read(fd.value, buffer.data(), buffer.size());
        check(n >= 0 && (total || (n >= 4 && !memcmp(buffer.data(), "PK\003\004", 4))), path.c_str());
        if (!n) break;
        total += n;
    }
    check(total == st.st_size, "partial package read");
    dprintf(2, "PASS verified read %s %lld bytes\n", name, static_cast<long long>(total));
}

struct LogOffer {
    uint32_t magic = 0x474f4c55;
    bool valid() const { return magic == 0x474f4c55; }
    bool descriptor() const { return true; }
};

// Only this test boots the standalone second stage against disposable
// filesystems. The host broker must never substitute it for hosted init.
[[noreturn]] static void secondStage(int channel) {
    // The prebuilt init uses /proc/mounts. Reproduce the hosted source
    // change with a private alias for this boot diagnostic only. Keep
    // subset=pid in force and never expose the broker's procfs.
    constexpr unsigned long flags = MS_NOSUID | MS_NODEV | MS_NOEXEC;
    check(!mkdir("/dev/tasks", 0755) &&
          !mount("/proc", "/dev/tasks", nullptr, MS_MOVE, nullptr) &&
          !mount("tmpfs", "/proc", "tmpfs", flags, "size=128k,mode=0755") &&
          !symlink("/dev/tasks/1", "/proc/1") &&
          !symlink("/dev/tasks/self", "/proc/self") &&
          !symlink("/dev/tasks/thread-self", "/proc/thread-self") &&
          !symlink("self/mounts", "/proc/mounts") &&
          !mount(nullptr, "/proc", nullptr, MS_REMOUNT | MS_RDONLY | flags, nullptr),
          "isolated mounts alias");
    check(!mkdir("/dev/socket", 0755) && !mkdir("/dev/pts", 0755) &&
          !mkdir("/dev/dm-user", 0755) && !mkfifo("/dev/kmsg", 0600), "private init devices");
    // Keep the pipe open while Android switches stdio to /dev/null and
    // before libbase lazily opens its own writer.
    frames::Fd log(open("/dev/kmsg", O_RDWR | O_NONBLOCK | O_CLOEXEC));
    check(log.value >= 0 &&
          frames::sendPacket(channel, LogOffer{}, log.value), "init logging");
    rom::sealForExec(false);
    char path[] = "PATH=/system/bin:/system_ext/bin:/vendor/bin";
    char* env[] = {path, nullptr};
    execle("/system/bin/init", "/system/bin/init", "second_stage", nullptr, env);
    _exit(126);
}

static void observe(rom::detail::GuestNamespace& guest, int channel) {
    using namespace std::chrono;
    frames::Fd log;
    LogOffer offer{};
    pollfd events[]{{channel, POLLIN, 0}, {guest.pidfd(), POLLIN, 0}};
    check(poll(events, 2, 10000) > 0 && frames::receive(channel, offer, log), "missing boot log");
    events[0] = {log.value, POLLIN, 0};
    const auto end = steady_clock::now() + seconds(12);
    std::string lines;
    while (lines.size() < 65536) {
        const auto left = duration_cast<milliseconds>(end - steady_clock::now()).count();
        if (left <= 0 || poll(events, 2, left) <= 0) break;
        if (events[0].revents & POLLIN) {
            char buffer[4096];
            auto n = read(log.value, buffer, std::min(sizeof(buffer), 65536 - lines.size()));
            if (n <= 0) break;
            lines.append(buffer, n);
        } else if (events[1].revents || (events[0].revents & (POLLHUP | POLLERR))) break;
    }
    for (auto& c : lines) if (c != '\n' && (c < 32 || c > 126)) c = '?';
    std::istringstream stream(lines);
    for (std::string line; std::getline(stream, line);)
        dprintf(2, "Android | %s\n", line.c_str());
    siginfo_t state{};
    if (!waitid(P_PIDFD, guest.pidfd(), &state, WEXITED | WNOWAIT | WNOHANG) && state.si_pid)
        dprintf(2, "Private init exit code %d status %d\n", state.si_code, state.si_status);
    for (auto marker : {"init second stage started!", "Created socket '/dev/socket/property_service'",
                        "processing action (early-init) from (/system/etc/init/hw/init.rc:"})
        if (lines.find(marker) == lines.npos) throw std::runtime_error(marker);
    dprintf(2, "OBSERVED Android second stage, property socket and early-init actions\n");
}

// Exercise the actual four descriptor handoff across the root switch.
// Use only synthetic inodes in temporary storage in the diskless VM.
static void bootFixture() {
    check(!mount("tmpfs", "/stage", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC,
                 "size=128k,mode=0700"), "boot fixture");
    for (int i = 0; i < hosted::count; ++i) {
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        snprintf(addr.sun_path, sizeof(addr.sun_path), "/stage/%s", hosted::names[i]);
        if (S_ISSOCK(hosted::modes[i])) {
            frames::Fd sock(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
            check(sock.value >= 0 && !bind(sock.value, reinterpret_cast<sockaddr*>(&addr),
                                          sizeof(addr)), "fixture socket");
        } else {
            frames::Fd file(open(addr.sun_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
            check(file.value >= 0, "fixture file");
        }
        frames::Fd pin(open(addr.sun_path, O_PATH | O_CLOEXEC | O_NOFOLLOW));
        check(!chmod(addr.sun_path, hosted::modes[i] & 0777) && pin.value >= 0 &&
              fcntl(pin.value, F_DUPFD, hosted::first + i) == hosted::first + i,
              "fixture descriptor");
    }
    check(hosted::prepareBootFiles("/stage"), "prepare boot mounts");
}

static void linkerConfig() {
    check(!mount("tmpfs", "/apex", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=1m") &&
          !mount("/bootstrap-apex", "/apex", nullptr, MS_BIND | MS_REC, nullptr) &&
          !mount("tmpfs", "/linkerconfig", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=8m"),
          "bootstrap mounts");
    const auto list = readFile("/apex/apex-info-list.xml");
    for (auto& module : rom::apex::modules) {
        const auto path = std::string("/apex/") + module.name;
        const auto manifest = readFile(path + "/apex_manifest.pb");
        const auto version = std::to_string(rom::apex::version(manifest, module));
        struct stat a{}, b{};
        struct statvfs fs{};
        constexpr auto required = ST_RDONLY | ST_NODEV | ST_NOSUID;
        check(list.find(module.file) != list.npos && !stat(path.c_str(), &a) &&
              !stat((path + "@" + version).c_str(), &b) && a.st_dev == b.st_dev &&
              !statvfs(path.c_str(), &fs) && (fs.f_flag & required) == required, module.name);
        dprintf(2, "PASS bootstrap APEX %s@%s\n", module.name, version.c_str());
    }
    auto run = [](const char* path, const char* option, const char* target) {
        const pid_t child = fork();
        check(child >= 0, "fork linker");
        if (!child) {
            if (close_range(0, ~0U, 0) || open("/dev/null", O_RDONLY) != 0) _exit(123);
            if (open("/linkerconfig/log", O_CREAT | O_TRUNC | O_WRONLY, 0600) != 1 ||
                    dup2(1, 2) != 2) _exit(124);
            char* env[] = {nullptr};
            execle(path, path, option, target, nullptr, env);
            _exit(126);
        }
        int status{};
        check(waitpid(child, &status, 0) == child, "wait for linker");
        auto output = readFile("/linkerconfig/log");
        dprintf(2, "%s status %d %.1500s\n", path, status, output.c_str());
        check(!status, "Android linker failed");
        return output;
    };
    run("/apex/com.android.runtime/bin/linkerconfig", "--target", "/linkerconfig");
    const auto config = readFile("/linkerconfig/ld.config.txt");
    dprintf(2, "Generated linker configuration %zu bytes\n", config.size());
    for (auto dir : {"dir.system = /system/bin/", "dir.vendor = /vendor/bin/",
                     "dir.product = /product/bin/"})
        check(config.find(dir) != config.npos, "missing linker configuration");
    const auto dependencies = run("/apex/com.android.runtime/bin/linker64", "--list",
                                  "/system/bin/servicemanager");
    for (auto lib : {"libbinder.so => /system/lib64/libbinder.so",
                     "libc.so => /apex/com.android.runtime/lib64/bionic/libc.so"})
        check(dependencies.find(lib) != dependencies.npos, "missing Binder or Bionic library");
    check(dependencies.find("failed to find generated linker configuration") == dependencies.npos,
          "linker ignored generated configuration");
    dprintf(2, "PASS Android linkerconfig from verified factory APEX\n");
}

enum class Probe { None, Mounts, Policy };
static void isolate(frames::Fd tree, bool diagnostic, bool bootstrap, Probe probe = Probe::None) {
    rom::detail::GuestNamespace guest;
    const rom::IdRange mapping{1000, 100000, 65535};
    // This separate, policy-free VM may only run namespace diagnostics.
    rom::Guest production;
    frames::Fd copy(dup(tree.value));
    check(copy.value >= 0, "copy guest tree");
    try {
        production.start(std::move(copy), mapping, mapping, [](int) { _exit(125); });
        throw std::logic_error("production boot admitted without helper");
    } catch (const std::runtime_error& error) {
        check(!strcmp(error.what(), "hosted Android policy preflight failed") &&
              production.pidfd() == -1, "production policy refusal");
    }
    dprintf(2, "PASS missing host query helper refused before guest clone\n");
    for (auto bad : {rom::IdRange{0, 100000, 65535}, {65534, 100000, 65535},
                     {100000, 100000, 65535}, {1000, 0, 65535}, {1000, 100000, 1024},
                     {1000, UINT32_MAX - 10, 65535}}) {
        try {
            bad.map();
            throw std::logic_error("unsafe ID range accepted");
        } catch (const std::invalid_argument&) {}
    }
    int pair[2];
    check(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair), "log channel");
    frames::Fd receiver(pair[0]), sender(pair[1]);
    guest.start(std::move(tree), mapping, mapping, [&](int root) {
        receiver.reset();
        umask(0022);
        if (!diagnostic) bootFixture();
        if (probe != Probe::None) {
            frames::Fd input(open("/init-apex", O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
            check(input.value >= 0 && fcntl(input.value, F_DUPFD, 47) == 47, "mount probe");
        }
        rom::detail::enterRoot(root, "/android", false);
        if (probe != Probe::None) {
            check(!close_range(3, 46, 0) && !close_range(52, ~0U, 0), "close probe descriptors");
            char program[] = "/init-apex", mode[] = "--uke-hosted";
            char policy[] = "policy";
            char* args[] = {program, mode, probe == Probe::Policy ? policy : nullptr, nullptr};
            char* env[] = {nullptr};
            execveat(47, "", args, env, AT_EMPTY_PATH);
            _exit(126);
        }
        check(dup2(sender.value, 3) == 3 && !close_range(4, hosted::first - 1, 0) &&
              !close_range(hosted::first + hosted::count, ~0U, 0), "close old descriptors");
        check(getpid() == 1 && !getppid() && !getuid() && !getgid(), "identity");
        // Mirror init's APEX namespace switch. A mere chroot can lose
        // its root on setns and expose the broker filesystem again.
        {
            frames::Fd original(open("/proc/self/ns/mnt", O_RDONLY | O_CLOEXEC));
            check(original.value >= 0 && !unshare(CLONE_NEWNS) &&
                  !setns(original.value, CLONE_NEWNS), "APEX namespace round trip");
        }
        for (const char* hidden : {"/source", "/stage", "/layout", "/dev/vda", "/dev/mapper",
                                   "/dev/loop-control", "/proc/sys", "/proc/2", "/proc/cmdline",
                                   "/proc/self/root/source", "/proc/self/cwd/layout"})
            check(access(hidden, F_OK) && errno == ENOENT, hidden);
        for (auto role : rom::roles) {
            struct stat st{};
            const auto path = std::string("/") + role;
            check(!stat(path.c_str(), &st) && st.st_uid == 0, "mapped owner");
        }
        check(!access("/system/bin/init", X_OK) && !access("/dev/null", R_OK | W_OK),
              "Android executable and standard devices");
        dprintf(2, "PASS isolated Android PID 1, mapped files, private Binder and hidden host paths\n");
        if (bootstrap) linkerConfig();
        if (diagnostic) {
            try {
                rom::detail::sealForExec(true, false);
                _exit(87);
            } catch (const std::system_error&) {}
            secondStage(3);
        }
        rom::detail::sealForExec(true, false);
        if (fcntl(3, F_GETFD) != -1 || errno != EBADF) _exit(88);
        if (!hosted::attachBootFiles()) _exit(89);
        for (int i = 0; i < hosted::count; ++i)
            if (fcntl(hosted::first + i, F_GETFD) != -1 || errno != EBADF) _exit(90);
        _exit(0);
    });
    sender.reset();
    if (diagnostic) return observe(guest, receiver.value);
    siginfo_t status{};
    check(!waitid(P_PIDFD, guest.pidfd(), &status, WEXITED | WNOWAIT) &&
          status.si_code == CLD_EXITED && status.si_status == (probe == Probe::Policy ? 125 : 0),
          "guest status");
    guest.stop();
    if (probe == Probe::Policy) dprintf(2, "PASS missing policy refused before Android services\n");
    if (probe == Probe::None) dprintf(2, "PASS four private boot mounts survived namespace switch, descriptors closed\n");
}

static void exercise(const std::string& record, const std::string& id) {
    check(!mkdir("/source", 0700) && !mkdir("/stage", 0700) && !mkdir("/android", 0700), "scratch");
    check(!mount("paired", "/source", "9p", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
                 "trans=virtio,version=9p2000.L,msize=131072"), "read-only fixture");
    frames::Fd dir(open("/source", O_DIRECTORY | O_PATH | O_CLOEXEC));
    rom::Source source(dir.value, id, readFile("/pin"), record);
    check(source.id() == id && !source.firstStage().empty(), "approved ROM");
    check(!chmod("/stage", 0755), "stage mode");
    try {
        rom::detail::staging("/stage");
        throw std::logic_error("public staging accepted");
    } catch (const std::invalid_argument&) {}
    check(!chmod("/stage", 0700), "private stage");
    const bool bootstrap = readFile("/proc/cmdline").find(" uke.apex=1 ") != std::string::npos;
    auto tree = bootstrap ? rom::bootstrapRoot(source, "/stage") : source.root("/stage");
    dprintf(2, "PASS pinned release and both Android init digests\n");
    check(access("/stage/system", F_OK) && errno == ENOENT, "staging leak");
    check(!move_mount(tree.value, "", AT_FDCWD, "/android", MOVE_MOUNT_F_EMPTY_PATH), "move tree");
    tree.reset();
    std::array<dev_t, rom::roles.size()> mounted{};
    for (size_t i = 0; i < mounted.size(); ++i) {
        const auto path = std::string("/android/") + rom::roles[i];
        struct stat st{};
        struct statvfs info{};
        constexpr auto wanted = ST_RDONLY | ST_NODEV | ST_NOSUID;
        check(!stat(path.c_str(), &st) && !statvfs(path.c_str(), &info) &&
              (info.f_flag & wanted) == wanted, "mount flags");
        for (size_t j = 0; j < i; ++j) check(st.st_dev != mounted[j], "missing submount");
        mounted[i] = st.st_dev;
        const auto prop = path + (i == 0 || i == 3 ? "/build.prop" : "/etc/build.prop");
        const auto data = readFile(prop);
        const auto expected = std::string("ro.") + rom::roles[i] + ".build.version.release=17\n";
        check(data.find(expected) != data.npos, "Android version");
        check(open((path + "/.write-test").c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600) < 0 &&
              errno == EROFS, "write exclusion");
        dprintf(2, "PASS %s dm-verity read-only Android 17\n", rom::roles[i]);
    }
    if (readFile("/proc/cmdline").find(" uke.gapps=1 ") != std::string::npos) {
        for (const char* name : {"PenguinSystemUI", "PenguinDex", "GoogleServicesFramework"})
            readPackage("system_ext", name);
        for (const char* name : {"Phonesky", "PrebuiltGmsCoreVic"}) readPackage("product", name);
    }
    frames::Fd probe, policy;
    if (bootstrap && !access("/init-apex", X_OK)) {
        probe.reset(open_tree(AT_FDCWD, "/android", OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC |
                              AT_RECURSIVE));
        policy.reset(open_tree(AT_FDCWD, "/android", OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC |
                               AT_RECURSIVE));
        check(probe.value >= 0 && policy.value >= 0, "clone mount probe tree");
    }
    frames::Fd childRoot(open_tree(AT_FDCWD, "/android", OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC |
                                   AT_RECURSIVE));
    check(childRoot.value >= 0 && !umount2("/android", UMOUNT_NOFOLLOW | MNT_DETACH), "teardown");
    if (probe.value >= 0) {
        isolate(std::move(probe), false, false, Probe::Mounts);
        isolate(std::move(policy), false, false, Probe::Policy);
    }
    isolate(std::move(childRoot), readFile("/proc/cmdline").find(" uke.second=1 ") != std::string::npos,
            bootstrap);
    for (auto dev : mounted) {
        const auto node = "/sys/dev/block/" + std::to_string(major(dev)) + ":" + std::to_string(minor(dev));
        for (unsigned i = 0; i < 200 && !access(node.c_str(), F_OK); ++i) usleep(10000);
        check(access(node.c_str(), F_OK) && errno == ENOENT, "leaked mapping");
    }
    for (unsigned i = 0; i < rom::roles.size() + (bootstrap ? std::size(rom::apex::modules) : 0); ++i) {
        const auto node = "/sys/block/loop" + std::to_string(i) + "/loop/backing_file";
        for (unsigned t = 0; t < 200 && !access(node.c_str(), F_OK); ++t) usleep(10000);
        check(access(node.c_str(), F_OK) && errno == ENOENT, "leaked loop");
    }
    dprintf(2, "PASS detached root, ARM64 init read and all mappings retired\n");
}

int main() {
    if (getpid() != 1 || getuid() || mount("proc", "/proc", "proc", 0, nullptr)) return 2;
    try {
        check(readFile("/proc/cmdline").find(" uke.rom=fixture ") != std::string::npos, "VM guard");
        check(!mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) &&
              !mount("sysfs", "/sys", "sysfs", 0, nullptr) &&
              !mount("devtmpfs", "/dev", "devtmpfs", 0, nullptr), "filesystems");
        for (auto path : {"/dm-mod.ko", "/dm-bufio.ko", "/dm-verity.ko",
                          "/netfs.ko", "/9pnet.ko", "/9pnet_virtio.ko", "/9p.ko"}) {
            frames::Fd module(open(path, O_RDONLY | O_CLOEXEC));
            check(!syscall(SYS_finit_module, module.value, "", 0), path);
        }
        exercise(readFile("/layout"), readFile("/id"));
    } catch (const std::exception& e) {
        dprintf(2, "FAIL Android root %s\n", e.what());
    }
    reboot(RB_POWER_OFF);
    return 1;
}
