// SPDX-License-Identifier: MIT
// Run with the PenguinOS bootstrap linker and libselinux in a diskless VM.
#include "uke-hosted-policy.hpp"
#include <fcntl.h>
#include <initializer_list>
#include <linux/android/binder.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static bool label(const char* file, const char* expected) {
    char* actual = nullptr;
    int rc = file ? lgetfilecon(file, &actual) : getcon(&actual);
    bool match = rc >= 0 && actual && !strcmp(expected, actual);
    if (actual) freecon(actual);
    return match;
}

static int invalidRequest(int code) {
    namespace d = uke::session::hosted::decision;
    if (!d::peer(d::slot) || !uke::session::hosted::Policy::readView()) return 71;
    if (code == 63) return close(d::slot) == 0 ? code : 72;
    d::Request sent{d::checkBootstrap, {}, {}};
    if (!d::snapshot(sent.status) || getrandom(sent.nonce, sizeof(sent.nonce), 0) != sizeof(sent.nonce))
        return 73;
    auto transmit = [&] {
        return send(d::slot, &sent, sizeof(sent), MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(sent);
    };
    if (code == 61) sent.operation = d::checkSecond;
    if (code == 62) sent.status.policyload ^= 1;
    if (code == 64) {
        d::Reply first{};
        constexpr auto apex = "system_u:system_r:uke_android_apexd_t:s0";
        constexpr auto manager = "system_u:system_r:uke_android_servicemanager_t:s0";
        if (!transmit() || !d::receive(d::slot, first, 5000) ||
            !d::matches(sent, first, apex, manager) || d::matches(sent, first, manager, apex)) return 74;
        first.request.nonce[0] ^= 1;
        if (d::matches(sent, first, apex, manager)) return 76;
        first.request = sent;
        first.avSequence = 0;
        if (d::matches(sent, first, apex, manager)) return 77;
        sent.operation = d::checkSecond;
    }
    pollfd wait{d::slot, POLLIN, 0};
    char byte{};
    if (!transmit() || poll(&wait, 1, 5000) != 1 || recv(d::slot, &byte, 1, MSG_DONTWAIT) != 0)
        return 75;
    return code;
}

enum class Request { Ping, Manager, Missing };
static bool transact(int fd, Request operation, uintptr_t base, size_t bytes) {
    // Android 17 kernel Parcel header, padded String16 interface and name.
    // checkService is the third method in this release's IServiceManager.
    struct Lookup {
        int32_t strictMode = 0, workSource = -1, header = 0x53595354;
        uint32_t length = 26;
        char16_t descriptor[28] = u"android.os.IServiceManager";
        uint32_t count = 7;
        char16_t name[8] = u"manager";
    } query;
    static_assert(sizeof(query) == 92);
    binder_transaction_data transaction{};
    if (operation == Request::Ping) {
        transaction.code = 0x5f504e47; // _PNG
    } else {
        if (operation == Request::Missing) memcpy(query.name, u"missing", sizeof(query.name));
        transaction.code = 3;
        transaction.data_size = sizeof(query);
        transaction.data.ptr.buffer = reinterpret_cast<uintptr_t>(&query);
    }
    transaction.flags = TF_ACCEPT_FDS;
    uint32_t command = BC_TRANSACTION;
    uint8_t out[sizeof(command) + sizeof(transaction)]{};
    memcpy(out, &command, sizeof(command));
    memcpy(out + sizeof(command), &transaction, sizeof(transaction));
    binder_write_read io{};
    io.write_buffer = reinterpret_cast<uintptr_t>(out);
    io.write_size = sizeof(out);
    uint8_t data[512];
    io.read_buffer = reinterpret_cast<uintptr_t>(data);
    io.read_size = sizeof(data);
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (ioctl(fd, BINDER_WRITE_READ, &io) < 0 || io.write_consumed != io.write_size ||
            io.read_consumed > sizeof(data)) return false;
        for (size_t pos = 0; pos + sizeof(command) <= io.read_consumed;) {
            memcpy(&command, data + pos, sizeof(command));
            pos += sizeof(command);
            if (command == BR_NOOP || command == BR_TRANSACTION_COMPLETE) continue;
            if (command != BR_REPLY || pos + sizeof(transaction) > io.read_consumed) return false;
            memcpy(&transaction, data + pos, sizeof(transaction));
            if (transaction.flags & TF_STATUS_CODE) return false;
            if (operation == Request::Ping)
                return !transaction.data_size && !transaction.offsets_size;
            auto within = [&](uintptr_t address, size_t length) {
                return length <= bytes && address >= base && address - base <= bytes - length;
            };
            const auto& ptr = transaction.data.ptr;
            flat_binder_object object{};
            int32_t exception{}, stability{};
            if (transaction.data_size != 8 + sizeof(object) ||
                !within(ptr.buffer, transaction.data_size)) return false;
            const auto* payload = reinterpret_cast<const uint8_t*>(ptr.buffer);
            memcpy(&exception, payload, 4);
            memcpy(&object, payload + 4, sizeof(object));
            memcpy(&stability, payload + 4 + sizeof(object), 4);
            if (exception) return false;
            if (operation == Request::Missing)
                return !transaction.offsets_size && object.hdr.type == BINDER_TYPE_BINDER &&
                       !object.binder && !object.cookie && !stability;
            binder_size_t offset{};
            if (transaction.offsets_size != sizeof(offset) ||
                !within(ptr.offsets, sizeof(offset))) return false;
            memcpy(&offset, reinterpret_cast<const void*>(ptr.offsets), sizeof(offset));
            return offset == 4 && object.hdr.type == BINDER_TYPE_HANDLE && stability != 0;
        }
        io.write_consumed = io.write_size = io.read_consumed = 0;
    }
    return false;
}

static bool askManager(Request operation) {
    int fd = open("/dev/binder", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    constexpr size_t bytes = 128 * 1024;
    void* map = mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE, fd, 0);
    alarm(4);
    bool ok = map != MAP_FAILED && transact(fd, operation, reinterpret_cast<uintptr_t>(map), bytes);
    alarm(0);
    if (map != MAP_FAILED) munmap(map, bytes);
    close(fd);
    return ok;
}

static bool refusedManager(bool stale) {
    constexpr auto path = "/system/bin/servicemanager";
    pid_t child = fork();
    if (child < 0) return false;
    if (!child) {
        alarm(3);
        if (stale) {
            int pair[2];
            char fd[24];
            uke::session::hosted::decision::Status status{};
            if (!uke::session::hosted::decision::snapshot(status) ||
                socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) _exit(111);
            ++status.policyload;
            snprintf(fd, sizeof(fd), "%d", pair[1]);
            if (send(pair[0], &status, sizeof(status), MSG_NOSIGNAL) != sizeof(status) ||
                close(pair[0]) || setenv("UKE_MANAGER_STATUS_FD", fd, 1)) _exit(112);
        }
        execl(path, path, nullptr);
        _exit(113);
    }
    int status{};
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 125;
}

static bool probeService(const char* path, bool bootstrap) {
    if (!uke::session::hosted::Policy::serviceContext(path)) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (!pid) {
        if (!uke::session::hosted::Policy::prepareExec(path)) _exit(109);
        if (bootstrap) execl(path, path, "--bootstrap", nullptr);
        else execl(path, path, nullptr);
        _exit(110);
    }
    int status{};
    pid_t done = 0;
    bool reached = false;
    for (int i = 0; i < 100 && !(done = waitpid(pid, &status, WNOHANG)); ++i) {
        usleep(20000);
        if (!bootstrap && askManager(Request::Ping)) {
            dprintf(2, "PASS real PenguinOS servicemanager replied to Binder PING_TRANSACTION\n");
            reached = askManager(Request::Manager) && askManager(Request::Missing);
            if (reached) dprintf(2, "PASS checkService returned manager handle and null for missing\n");
            break;
        }
    }
    int log = open("/dev/kmsg", O_RDONLY | O_CLOEXEC);
    char buffer[4096]{};
    if (log >= 0) {
        if (read(log, buffer, sizeof(buffer)-1) > 0) {
            dprintf(2, "service log %s\n", buffer);
            if (!bootstrap && strstr(buffer, "Could not self register")) reached = false;
            if (bootstrap && strstr(buffer, "apexd: Started. subcommand = --bootstrap") &&
                strstr(buffer, "Need to pre-allocate") && access("/dev/loop-control", F_OK) &&
                errno == ENOENT) {
                dprintf(2, "OBSERVED real apexd waiting for absent loop-control\n");
                reached = true;
            }
        }
        close(log);
    }
    dprintf(2, "service %s done=%d status=%d\n", path, done, status);
    if (!done) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    return reached && done == 0;
}

int main(int argc, char** argv) {
    if (getpid() != 1 || getppid() || getuid() || getgid() ||
        prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return 41;
    if (!label(nullptr, "system_u:system_r:uke_android_init_t:s0")) return 42;
    if (!label("/system/bin/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0")) return 43;
    if (!label("/system/bin/servicemanager",
               "system_u:object_r:uke_android_servicemanager_exec_t:s0")) return 44;
    if (argc == 2 && !strcmp(argv[1], "order")) return invalidRequest(61);
    if (argc == 2 && !strcmp(argv[1], "stale")) return invalidRequest(62);
    if (argc == 2 && !strcmp(argv[1], "disconnect")) return invalidRequest(63);
    if (argc == 2 && !strcmp(argv[1], "repeated")) return invalidRequest(64);
    if (argc == 2 && !strcmp(argv[1], "live")) {
        const int fd = uke::session::hosted::decision::slot;
        if (!uke::session::hosted::decision::peer(fd)) return 55;
        if (!uke::session::hosted::Policy::ready()) return 56;
        execl("/bionic", "/bionic", "resume", nullptr);
        return 57;
    }
    if (argc == 2 && !strcmp(argv[1], "resume")) {
        using Policy = uke::session::hosted::Policy;
        if (Policy::hosted() || !Policy::resume()) return 58;
        if (fcntl(uke::session::hosted::decision::slot, F_GETFD) != -1 || errno != EBADF) return 59;
        const char* a = Policy::serviceContext("/system/bin/apexd");
        const char* s = Policy::serviceContext("/system/bin/servicemanager");
        if (!a || strcmp(a, "system_u:system_r:uke_android_apexd_t:s0") ||
            !s || strcmp(s, "system_u:system_r:uke_android_servicemanager_t:s0") ||
            Policy::serviceContext("/system/bin/init") || Policy::serviceContext("/svc/apexd"))
            return 60;
        if (!access("/system/lib64/libbinder.so", F_OK)) {
            if (!refusedManager(false) || !refusedManager(true)) return 79;
            dprintf(2, "PASS servicemanager refused missing and stale registration decisions\n");
            bool sm = probeService("/system/bin/servicemanager", false);
            bool apex = probeService("/system/bin/apexd", true);
            if (!sm || !apex) return 78;
        }
        return 54;
    }
    if (argc == 2 && !strcmp(argv[1], "incomplete")) {
        if (uke::session::hosted::Policy::readView() || is_selinux_enabled()) return 53;
        return 52;
    }
    if (argc == 2 && !strcmp(argv[1], "gate")) {
        if (uke::session::hosted::Policy::ready() || is_selinux_enabled() != 1 ||
            security_getenforce() != 1) return 49;
        return 50;
    }
    if (!uke::session::hosted::Policy::readView()) return 45;
    if (security_getenforce() != 1 || !is_selinux_enabled()) return 46;
    for (const char* node : {"/sys/fs/selinux/load", "/sys/fs/selinux/policy",
                             "/sys/fs/selinux/create", "/sys/fs/selinux/access",
                             "/sys/fs/selinux/commit_pending_bools", "/sys/devices"}) {
        struct stat st{};
        if (!lstat(node, &st) || errno != ENOENT) return 47;
    }
    if (open("/sys/fs/selinux/enforce", O_WRONLY | O_CLOEXEC) >= 0) return 48;
    char* dest = nullptr;
    if (!security_compute_create("system_u:system_r:uke_android_init_t:s0",
                                 "system_u:object_r:uke_android_apexd_exec_t:s0",
                                 string_to_security_class("process"), &dest) ||
        errno != ENOENT || dest) return 51;
    return 40;
}
