// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/android/binder.h>
#include <linux/android/binderfs.h>
#include <linux/magic.h>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <system_error>
#include <unistd.h>

namespace uke::session {
inline constexpr std::array names{"binder", "hwbinder", "vndbinder"};

inline void require(bool ok, const char* operation) {
    if (!ok) throw std::system_error(errno, std::generic_category(), operation);
}

struct Fd {
    int fd;
    explicit Fd(int value) : fd(value) { require(fd >= 0, "open"); }
    ~Fd() { close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};

// Called by PID 1 inside a new user, PID and private mount namespace.
// dev is a fresh tmpfs created for this session. No host nodes are imported.
inline std::array<dev_t, 3> setup_binder(const std::string& dev) {
    if (getpid() != 1 || geteuid() != 0 || dev.empty() || dev.front() != '/' || dev == "/dev")
        throw std::runtime_error("expected isolated session init and staging directory");
    struct statfs fs {};
    require(statfs(dev.c_str(), &fs) == 0, "stat guest dev");
    if (fs.f_type != TMPFS_MAGIC) throw std::runtime_error("expected a private tmpfs");
    const auto root = dev + "/binderfs";
    require(mkdir(root.c_str(), 0755) == 0, "create guest binderfs");
    require(mount("binder", root.c_str(), "binder", MS_NOSUID | MS_NOEXEC, "max=3") == 0,
            "mount guest binderfs");
    std::array<dev_t, 3> ids{};
    std::set<dev_t> used;
    const Fd control(open((root + "/binder-control").c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto name = names[i];
        const std::string relative = std::string("binderfs/") + name;
        const auto path = dev + "/" + relative;
        struct stat info {};
        if (lstat(path.c_str(), &info) < 0) {
            require(errno == ENOENT, "check binder node");
            binderfs_device request{};
            std::memcpy(request.name, name, std::strlen(name) + 1);
            require(ioctl(control.fd, BINDER_CTL_ADD, &request) == 0, "allocate binder device");
            require(lstat(path.c_str(), &info) == 0, "stat allocated binder device");
            if (info.st_rdev != makedev(request.major, request.minor))
                throw std::runtime_error("unexpected binder device number");
        }
        if (!S_ISCHR(info.st_mode) || !used.insert(info.st_rdev).second)
            throw std::runtime_error("invalid binder domain");
        ids[i] = info.st_rdev;
        const Fd handle(open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW));
        binder_version version{};
        require(ioctl(handle.fd, BINDER_VERSION, &version) == 0, "read binder version");
        if (version.protocol_version != BINDER_CURRENT_PROTOCOL_VERSION)
            throw std::runtime_error("unsupported binder ABI");
        // Android app UIDs must be able to connect inside this instance.
        require(fchmod(handle.fd, 0666) == 0, "set guest binder permissions");
        require(symlink(relative.c_str(), (dev + "/" + name).c_str()) == 0, "link binder device");
    }
    return ids;
}
} // namespace uke::session
