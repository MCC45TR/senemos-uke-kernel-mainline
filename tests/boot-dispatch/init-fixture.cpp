/* SPDX-License-Identifier: MIT */
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

std::string read(const char* path)
{
    std::ifstream stream(path);
    return {std::istreambuf_iterator<char>(stream), {}};
}

bool absent(const char* path)
{
    struct stat info {};
    return lstat(path, &info) == -1 && errno == ENOENT;
}

} // namespace

int main()
{
    const auto target = read("/target");
    const bool android = target == "android\n";
    const auto record = read("/.uke-boot-selection");
    const auto expected_record = android
        ? "schema_version=1\ntarget_os=android\nandroid_bootstrap_id=fixture\n"
        : "schema_version=1\ntarget_os=linux\nlinux_root_profile=linux\nsource=default\nrelease_id=";
    bool clean = getpid() == 1 && (android || target == "linux\n") &&
        absent("/.uke-dispatch") && absent("/.uke-init-next") && absent("/dev/input") &&
        record.starts_with(expected_record);
    if (android && clean) {
        const auto source = std::string_view(record).substr(std::char_traits<char>::length(expected_record));
        struct stat console {};
        clean = (source.starts_with("source=fixture\nrelease_id=") ||
                 source.starts_with("source=physical-key\nrelease_id=")) &&
            absent("/dev/null") && absent("/dev/kmsg") && absent("/dev/urandom") &&
            lstat("/dev/console", &console) == 0 && S_ISCHR(console.st_mode) && (console.st_mode & 0777) == 0600;
    }
    constexpr auto root_config = "/etc/cmdline.d/85-uke-unified-root.conf";
    clean = clean && (android ? absent(root_config) :
        read(root_config) == "root=PARTLABEL=linux rootfstype=ext4 rootflags=rw\n");
    for (int fd = 3; fd < 64; ++fd) {
        const bool closed = fcntl(fd, F_GETFD) == -1 && errno == EBADF;
        clean = clean && closed;
    }
    clean = clean && waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD;
    struct stat original {}, hardlink {};
    clean = clean && stat("/target", &original) == 0 && stat("/target-alias", &hardlink) == 0 &&
        original.st_ino == hardlink.st_ino && original.st_uid == 1234 && original.st_gid == 1235 &&
        (original.st_mode & 0777) == 0640;
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) < 0)
        clean = false;
    else {
        const auto mounts = read("/proc/self/mountinfo");
        clean = clean && !mounts.empty() && mounts.find("/.uke-dispatch") == std::string::npos;
        if (umount("/proc") < 0)
            clean = false;
    }
    std::fprintf(stderr, "fixture-init: %s %s\n", android ? "android" : "linux", clean ? "PASS" : "FAIL");
    return reboot(RB_POWER_OFF);
}
