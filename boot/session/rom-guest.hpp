// SPDX-License-Identifier: MIT
#pragma once

#include "binder.hpp"
#include "boot-files.hpp"
#include "policy-launch.hpp"
#include "policy-view.hpp"
#include "rom-source.hpp"
#include <grp.h>
#include <linux/sched.h>
#include <poll.h>
#include <sys/pidfd.h>
#include <sys/prctl.h>
#include <sys/wait.h>

namespace uke::session::rom {

// The login and subordinate range come from the trusted local allocator.
// Guest root maps to the login, all remaining IDs use dedicated sub-IDs.
struct IdRange {
    uint32_t login, base, count;
    std::string map() const {
        const auto end = uint64_t(base) + count;
        if (!login || login == 65534 || login == UINT32_MAX || base <= 65534 ||
                count < 65535 || end > UINT32_MAX || (login >= base && login < end))
            throw std::invalid_argument("invalid Android subordinate ID range");
        return "0 " + std::to_string(login) + " 1\n1 " + std::to_string(base) +
               " " + std::to_string(count) + "\n";
    }
};

namespace detail {
// Single-threaded broker only. Consume a freshly verified detached tree.
// The child runs only trusted bootstrap code until the owner explicitly
// executes the separately authorized hosted product.
class GuestNamespace {
    frames::Fd process;
    static void writeMap(const std::string& file, const std::string& line) {
        frames::Fd fd(open(file.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW));
        detail::checked(fd.value >= 0 && write(fd.value, line.data(), line.size()) == ssize_t(line.size()),
                        "map Android IDs");
    }

    static void enter(int gate) {
        char go;
        detail::checked(getpid() == 1 && recv(gate, &go, 1, 0) == 1 && go == 'G' &&
                        !setgroups(0, nullptr) && !setresgid(0, 0, 0) && !setresuid(0, 0, 0),
                        "enter Android user namespace");
        detail::checked(!prctl(PR_SET_PDEATHSIG, SIGKILL) && !prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) &&
                        !mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) &&
                        !sethostname("android", 7), "make Android namespaces private");
        // Check the broker again after installing the death signal.
        detail::checked(send(gate, "A", 1, MSG_NOSIGNAL) == 1, "confirm Android parent");
    }
public:
    GuestNamespace() = default;
    GuestNamespace(const GuestNamespace&) = delete;
    GuestNamespace& operator=(const GuestNamespace&) = delete;
    ~GuestNamespace() { stop(); }
    int pidfd() const { return process.value; }
    void stop() {
        if (process.value < 0) return;
        pidfd_send_signal(process.value, SIGKILL, nullptr, 0);
        siginfo_t result{};
        while (waitid(P_PIDFD, process.value, &result, WEXITED) && errno == EINTR) {}
        process.reset();
    }

    // Low-level namespace setup, also used for service-free diagnostics.
    template<class Bootstrap>
    void start(frames::Fd tree, IdRange users, IdRange groups, Bootstrap bootstrap) {
        if (process.value >= 0 || tree.value < 0 || getuid() || geteuid())
            throw std::invalid_argument("expected privileged Android broker and fresh tree");
        const auto uid = users.map(), gid = groups.map();
        int fds[2];
        detail::checked(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds), "Android gate");
        frames::Fd owner(fds[0]), guest(fds[1]);
        clone_args args{};
        args.flags = CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWIPC |
                     CLONE_NEWNET | CLONE_NEWUTS | CLONE_NEWCGROUP | CLONE_PIDFD;
        args.pidfd = reinterpret_cast<uintptr_t>(&process.value);
        args.exit_signal = SIGCHLD;
        const auto pid = syscall(SYS_clone3, &args, sizeof(args));
        detail::checked(pid >= 0, "clone Android guest");
        if (!pid) {
            owner.reset();
            try {
                enter(guest.value);
                guest.reset();
                bootstrap(tree.value);
            } catch (const std::exception& failure) {
                dprintf(2, "Android bootstrap failed: %s\n", failure.what());
            }
            _exit(125);
        }
        guest.reset();
        try {
            const auto prefix = "/proc/" + std::to_string(pid) + "/";
            writeMap(prefix + "uid_map", uid);
            writeMap(prefix + "gid_map", gid);
            frames::Fd userns(open((prefix + "ns/user").c_str(), O_RDONLY | O_CLOEXEC));
            mount_attr attrs{};
            attrs.attr_set = MOUNT_ATTR_IDMAP;
            attrs.userns_fd = userns.value;
            detail::checked(userns.value >= 0 && !mount_setattr(tree.value, "", AT_EMPTY_PATH |
                            AT_RECURSIVE, &attrs, sizeof(attrs)), "idmap Android filesystems");
            char reply;
            pollfd wait{owner.value, POLLIN, 0};
            detail::checked(send(owner.value, "G", 1, MSG_NOSIGNAL) == 1 &&
                            poll(&wait, 1, 5000) == 1 &&
                            recv(owner.value, &reply, 1, 0) == 1 && reply == 'A', "Android guest gate");
        } catch (...) {
            stop();
            throw;
        }
    }
};
} // namespace detail

class Guest final : private detail::GuestNamespace {
public:
    using GuestNamespace::pidfd;
    using GuestNamespace::stop;

    template<class Bootstrap>
    void start(frames::Fd tree, IdRange users, IdRange groups, Bootstrap bootstrap) {
        hosted::PolicyChannel channel;
        if (pidfd() >= 0 || tree.value < 0 || getuid() || geteuid() || !channel.begin())
            throw std::runtime_error("hosted Android policy preflight failed");
        GuestNamespace::start(std::move(tree), users, groups, [&](int root) {
            if (!channel.exportToChild()) _exit(125);
            bootstrap(root);
        });
        if (!channel.finish()) {
            stop();
            throw std::runtime_error("hosted Android policy query failed");
        }
    }
};

// The staging path is created by the trusted broker before cloning.
// Clone only the guest subtree. Android switches mount namespaces during
// APEX setup, so even the namespace root must contain no broker paths.
namespace detail {
inline void enterRoot(int tree, const std::string& staging, bool hostedPolicy) {
    if (getpid() != 1 || getuid() || geteuid() || getgid() || getegid() ||
            staging.size() < 2 || staging.front() != '/' || tree < 0)
        throw std::invalid_argument("expected isolated Android PID 1");
    constexpr unsigned long flags = MS_NOSUID | MS_NODEV | MS_NOEXEC;
    struct stat info{};
    detail::checked(!lstat(staging.c_str(), &info) && S_ISDIR(info.st_mode) &&
                    (info.st_mode & 07777) == 0700 &&
                    !mount("tmpfs", staging.c_str(), "tmpfs", flags, "size=1m,mode=0700"),
                    "stage isolated root");
    const auto root = staging + "/root";
    detail::checked(!mkdir(root.c_str(), 0700) &&
                    !move_mount(tree, "", AT_FDCWD, root.c_str(), MOVE_MOUNT_F_EMPTY_PATH),
                    "attach isolated Android tree");
    const auto dev = root + "/dev";
    detail::checked(!lstat(dev.c_str(), &info) && S_ISDIR(info.st_mode) &&
                    !mount("tmpfs", dev.c_str(), "tmpfs", flags, "size=32m,mode=0755"),
                    "create Android dev");
    setup_binder(dev);
    // Only the four standard character devices. No console, kernel
    // log, block devices, host Binder nodes or device directory.
    struct Node { const char* name; unsigned minorId; };
    for (const auto node : {Node{"null", 3}, Node{"zero", 5}, Node{"random", 8}, Node{"urandom", 9}}) {
        const auto target = dev + "/" + node.name;
        frames::Fd file(open(target.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600));
        const auto path = std::string("/dev/") + node.name;
        frames::Fd copy(open_tree(AT_FDCWD, path.c_str(), OPEN_TREE_CLOEXEC | OPEN_TREE_CLONE |
                                 AT_SYMLINK_NOFOLLOW));
        struct stat st{};
        if (file.value < 0 || copy.value < 0 || fstat(copy.value, &st) || !S_ISCHR(st.st_mode) ||
                st.st_rdev != makedev(1, node.minorId))
            throw std::runtime_error("unexpected standard character device");
        detail::checked(!move_mount(copy.value, "", AT_FDCWD, target.c_str(), MOVE_MOUNT_F_EMPTY_PATH),
                        "attach standard character device");
    }
    if (hostedPolicy)
        detail::checked(hosted::mountPolicyView(root + "/sys"), "attach read-only SELinux view");
    frames::Fd isolated(open_tree(AT_FDCWD, root.c_str(), OPEN_TREE_CLOEXEC |
                                  OPEN_TREE_NAMESPACE | AT_RECURSIVE | AT_SYMLINK_NOFOLLOW));
    detail::checked(isolated.value >= 0 && !setns(isolated.value, CLONE_NEWNS) &&
                    !chdir("/"), "enter Android mount namespace");
    detail::checked(!lstat("/proc", &info) && S_ISDIR(info.st_mode) &&
                    !mount("proc", "/proc", "proc", flags | MS_RDONLY, "hidepid=2,subset=pid"),
                    "mount private Android proc");
    // Android sets up scoped-storage propagation here before parsing RC
    // files. None of these paths may resolve into the read-only ROM.
    detail::checked(!lstat("/mnt", &info) && S_ISDIR(info.st_mode) &&
                    !mount("tmpfs", "/mnt", "tmpfs", flags, "size=16m,mode=0755,gid=1000") &&
                    !mkdir("/mnt/vendor", 0755) && !mkdir("/mnt/product", 0755),
                    "prepare Android mount staging");
    for (const char* path : {"/debug_ramdisk", "/second_stage_resources"})
        detail::checked(!lstat(path, &info) && S_ISDIR(info.st_mode) &&
                        !mount("tmpfs", path, "tmpfs", flags, "size=1m,mode=0755"),
                        "prepare Android temporary resources");
}

} // namespace detail

inline void enterRoot(int tree, const std::string& staging) {
    detail::enterRoot(tree, staging, true);
}

// Last step in trusted PID 1 before exec with an explicit environment.
// Fail closed on missing endpoints. Never return to the broker loop.
namespace detail {
inline void sealForExec(bool keepBootFiles, bool requirePolicy) {
    if (!hosted::sessionInit() || prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1)
        throw std::logic_error("expected restricted Android init");
    frames::Fd null(open("/dev/null", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    struct stat st{};
    detail::checked(null.value >= 3 && !fstat(null.value, &st) && S_ISCHR(st.st_mode) &&
                    st.st_rdev == makedev(1, 3), "validate Android standard device");
    for (int i = 0; i < 3; ++i)
        detail::checked(dup2(null.value, i) == i, "replace Android stdio");
    null.reset();
    if (keepBootFiles) {
        for (int i = 0; i < hosted::count; ++i) {
            const int fd = hosted::first + i;
            detail::checked(hosted::identity(fd, i, st, 0, 0) && hosted::restricted(fd) &&
                            fcntl(fd, F_GETFD) == 0, "check Android boot descriptor");
        }
        static_assert(hosted::decision::slot == hosted::first + hosted::count);
        if (requirePolicy)
            detail::checked(fcntl(hosted::decision::slot, F_GETFD) == 0 &&
                            hosted::decision::peer(hosted::decision::slot), "check policy channel");
        detail::checked(!close_range(3, hosted::first - 1, 0) &&
                        !close_range(hosted::decision::slot + int(requirePolicy), ~0U, 0), "seal hosted init");
    } else {
        detail::checked(!close_range(3, ~0U, 0), "seal Android init");
    }
}
} // namespace detail

inline void sealForExec(bool keepBootFiles) {
    detail::sealForExec(keepBootFiles, keepBootFiles);
}
} // namespace uke::session::rom
