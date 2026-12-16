// SPDX-License-Identifier: MIT
#include "../../boot/session/binder.hpp"
#include <cstdint>
#include <fcntl.h>
#include <grp.h>
#include <iostream>
#include <string_view>
#include <sys/mman.h>
#include <sys/wait.h>

using namespace uke::session;

static void verify(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

static void send_message(const char* domain, std::uint32_t token) {
    require(setgroups(0, nullptr) == 0, "clear supplementary groups");
    require(setresgid(10000, 10000, 10000) == 0 && setresuid(10000, 10000, 10000) == 0, "switch to app UID");
    const Fd client(open(domain, O_RDWR | O_CLOEXEC));
    binder_transaction_data transaction{};
    transaction.code = token;
    transaction.flags = TF_ONE_WAY;
    transaction.data_size = sizeof token;
    transaction.data.ptr.buffer = reinterpret_cast<binder_uintptr_t>(&token);
    const std::uint32_t command = BC_TRANSACTION;
    std::array<unsigned char, sizeof(command) + sizeof(transaction)> packet{};
    std::memcpy(packet.data(), &command, sizeof command);
    std::memcpy(packet.data() + sizeof command, &transaction, sizeof transaction);
    binder_write_read io{};
    io.write_size = packet.size();
    io.write_buffer = reinterpret_cast<binder_uintptr_t>(packet.data());
    require(ioctl(client.fd, BINDER_WRITE_READ, &io) == 0, "issue binder transaction");
    verify(io.write_consumed == packet.size(), "short binder write");
}

// One independent manager per domain, one mapped app UID per transaction.
static void transfer(const char* name, std::uint32_t token, int ready, int resume) {
    const Fd manager(open(name, O_RDWR | O_CLOEXEC));
    constexpr std::size_t bytes = 1024 * 1024;
    auto* map = mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE | MAP_NORESERVE, manager.fd, 0);
    require(map != MAP_FAILED, "map manager");
    int zero = 0;
    require(ioctl(manager.fd, BINDER_SET_CONTEXT_MGR, &zero) == 0, "register context manager");
    char signal = 0;
    verify(write(ready, "R", 1) == 1 && read(resume, &signal, 1) == 1 && signal == 'T',
           "missing barrier acknowledgement");
    const auto sender = fork();
    require(sender >= 0, "fork sender");
    if (!sender) {
        close(manager.fd);
        try { send_message(name, token); }
        catch (const std::exception& err) { std::cerr << err.what() << '\n'; _exit(1); }
        _exit(0);
    }
    std::uint32_t enter = BC_ENTER_LOOPER;
    std::array<unsigned char, 512> packet{};
    binder_write_read io{};
    io.write_size = sizeof enter;
    io.write_buffer = reinterpret_cast<binder_uintptr_t>(&enter);
    io.read_size = packet.size();
    io.read_buffer = reinterpret_cast<binder_uintptr_t>(packet.data());
    bool received = false;
    for (unsigned attempt = 0; !received && attempt < 4; ++attempt) {
        io.read_consumed = 0;
        require(ioctl(manager.fd, BINDER_WRITE_READ, &io) == 0, "read binder transaction");
        std::size_t offset = 0;
        while (offset + 4 <= io.read_consumed) {
            std::uint32_t command;
            std::memcpy(&command, packet.data() + offset, sizeof command);
            offset += 4;
            if (command == BR_NOOP || command == BR_SPAWN_LOOPER) continue;
            verify(command == BR_TRANSACTION && offset + sizeof(binder_transaction_data) <= io.read_consumed,
                   "unexpected binder command");
            binder_transaction_data t{};
            std::memcpy(&t, packet.data() + offset, sizeof t);
            offset += sizeof t;
            auto base = reinterpret_cast<binder_uintptr_t>(map);
            verify(t.code == token && t.sender_euid == 10000 && t.data_size == sizeof token &&
                   t.data.ptr.buffer >= base && t.data.ptr.buffer - base <= bytes - sizeof token, "wrong binder sender or domain");
            verify(!std::memcmp(reinterpret_cast<void*>(t.data.ptr.buffer), &token, sizeof token), "cross-session data");
            received = true;
        }
        io.write_consumed = io.write_size = 0;
    }
    verify(received, "no binder transaction");
    int status = 0;
    verify(waitpid(sender, &status, 0) == sender && status == 0, "client failed");
    require(munmap(map, bytes) == 0, "unmap manager");
}

static int run(const std::string& dev, std::uint32_t token, int out, int in, bool ipc) try {
    require(mount("tmpfs", dev.c_str(), "tmpfs", MS_NOSUID | MS_NOEXEC, "size=1m,mode=0755") == 0, "mount private dev");
    const auto ids = setup_binder(dev);
    require(chdir(dev.c_str()) == 0, "enter private dev");
    require(write(out, &ids, sizeof ids) == sizeof ids, "send device IDs");
    if (ipc) {
        for (std::size_t n = 0; n < names.size(); ++n)
            transfer(names[n], token + static_cast<std::uint32_t>(n), out, in);
    }
    require(chdir("/") == 0, "leave private dev");
    require(umount((dev + "/binderfs").c_str()) == 0, "unmount binderfs");
    require(umount(dev.c_str()) == 0, "unmount dev");
    return 0;
} catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
}

#ifndef UKE_BINDER_TEST_VM
int main(int argc, char** argv) {
    if (argc != 3 || getpid() != 1 || geteuid() ||
        (std::string_view(argv[2]) != "--devices" && std::string_view(argv[2]) != "--ipc")) return 2;
    const Fd sink(open("/dev/null", O_WRONLY | O_CLOEXEC));
    return run(argv[1], 0x100, sink.fd, STDIN_FILENO, std::string_view(argv[2]) == "--ipc");
}
#else
#include <fstream>
#include <sched.h>
#include <sys/reboot.h>
#include <sys/socket.h>

struct Session {
    int control, peer;
    pid_t pid;
    std::uint32_t base;
    alignas(16) char stack[128 * 1024];
};

static int child(void* raw) try {
    const auto& s = *static_cast<Session*>(raw);
    close(s.control);
    char start = 0;
    verify(read(s.peer, &start, 1) == 1 && start == 'G', "missing UID map");
    require(setgroups(0, nullptr) == 0 && setresgid(0, 0, 0) == 0 && setresuid(0, 0, 0) == 0,
            "enter guest UID range");
    require(mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) == 0, "make mounts private");
    return run("/stage", s.base, s.peer, s.peer, true);
} catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
}

static void pair_test() {
    static std::array<Session, 2> sessions{};
    std::set<dev_t> devices;
    std::uint32_t first = 100000;
    for (auto& s : sessions) {
        int pair[2];
        require(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0, "open channel");
        s.control = pair[0];
        s.peer = pair[1];
        s.base = first;
        s.pid = clone(child, s.stack + sizeof s.stack,
                      CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWNET |
                      CLONE_NEWIPC | CLONE_NEWUTS | SIGCHLD, &s);
        require(s.pid > 0, "clone guest");
        close(s.peer);
        for (auto map : {"uid_map", "gid_map"}) {
            const auto path = "/proc/" + std::to_string(s.pid) + "/" + map;
            const Fd fd(open(path.c_str(), O_WRONLY | O_CLOEXEC));
            const auto line = "0 " + std::to_string(first) + " 65536\n";
            require(write(fd.fd, line.c_str(), line.size()) == static_cast<ssize_t>(line.size()), "map IDs");
        }
        first += 100000;
        require(write(s.control, "G", 1) == 1, "start session");
        std::array<dev_t, 3> ids{};
        verify(read(s.control, &ids, sizeof ids) == sizeof ids, "missing device IDs");
        for (auto id : ids) verify(devices.insert(id).second, "overlapping Binder instances");
    }
    for (auto domain : names) {
        for (auto& s : sessions) {
            char ready = 0;
            verify(read(s.control, &ready, 1) == 1 && ready == 'R', "manager failed");
        }
        for (auto& s : sessions) require(write(s.control, "T", 1) == 1, "resume manager");
        std::cerr << "paired context managers " << domain << '\n';
    }
    for (auto& s : sessions) {
        int status;
        verify(waitpid(s.pid, &status, 0) == s.pid && status == 0, "session failed");
        close(s.control);
    }
    verify(access("/stage/binderfs", F_OK) < 0 && errno == ENOENT, "mount escaped");
}

int main() {
    if (getpid() != 1 || mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr)) return 2;
    std::ifstream cmdline("/proc/cmdline");
    std::string word;
    while (cmdline >> word && word != "uke.binder.test=pair") {}
    if (word != "uke.binder.test=pair") return 2;
    try {
        pair_test();
        std::cerr << "PASS two sessions six Binder domains mapped UID 10000\n";
    } catch (const std::exception& err) {
        std::cerr << "FAIL " << err.what() << '\n';
    }
    reboot(RB_POWER_OFF);
    return 1;
}
#endif
