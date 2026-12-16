// SPDX-License-Identifier: MIT
#pragma once

#include "publication.hpp"

#include <cstring>
#include <linux/btrfs.h>
#include <linux/magic.h>
#include <sys/ioctl.h>
#include <sys/statfs.h>
#include <sys/wait.h>
#include <sstream>

namespace uke::boot_selector {

inline constexpr char fedora_observation_dir[] = "/var/lib/uke-boot-selector";
inline constexpr std::string_view observation_schema = "uke-fedora-boot-v1\n";

// Only used by record-fedora on the installed OS. The early selector
// never executes a program from a data partition.
inline bool confirmed_linux_profile(const char *helper) {
    int pipes[2];
    if (pipe2(pipes, O_CLOEXEC) < 0) return false;
    const auto child = fork();
    if (child == 0) {
        close(pipes[0]);
        if (pipes[1] == STDOUT_FILENO) {
            if (fcntl(STDOUT_FILENO, F_SETFD, 0) < 0) _exit(126);
        } else {
            if (dup2(pipes[1], STDOUT_FILENO) < 0) _exit(126);
            close(pipes[1]);
        }
        execl(helper, helper, "check", static_cast<char *>(nullptr));
        _exit(127);
    }
    close(pipes[1]);
    std::array<char, 7> data{};
    std::size_t used = 0;
    bool complete = false;
    {
        // Close the reader before waiting, even after oversized output.
        Descriptor input(pipes[0]);
        if (child < 0) return false;
        while (used < data.size()) {
            const auto count = read(input.fd, data.data() + used, data.size() - used);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) {
                complete = count == 0;
                break;
            }
            used += static_cast<std::size_t>(count);
        }
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) return false;
    return complete && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
           std::string_view(data.data(), used) == "linux\n";
}

inline bool fedora_observation_matches(const std::string &cmdline, std::string_view label,
                                       const char *helper) {
    std::istringstream words(cmdline);
    std::string word;
    unsigned markers = 0, profiles = 0, roots = 0;
    bool matches = false;
    while (words >> word) {
        if (word == "senemos.boot=unified-v1") ++markers;
        if (word.rfind("senemos.boot=", 0) == 0) ++profiles;
        if (word.rfind("root=", 0) == 0) {
            ++roots;
            matches = word == "root=PARTLABEL=" + std::string(label);
        }
    }
    if (markers == 0) return roots == 1 && matches;
    return markers == 1 && profiles == 1 && roots == 0 && label == "linux" &&
           confirmed_linux_profile(helper);
}

inline dev_t physical_fedora_root() {
    Descriptor root(open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    struct statfs filesystem{};
    struct stat info{};
    if (fstat(root.fd, &info) < 0 || fstatfs(root.fd, &filesystem) < 0)
        throw std::runtime_error("Cannot verify mounted Fedora root");
    if (filesystem.f_type != BTRFS_SUPER_MAGIC) return info.st_dev;
    // Btrfs mount device numbers are anonymous. Resolve the only physical member.
    btrfs_ioctl_fs_info_args layout{};
    btrfs_ioctl_dev_info_args member{};
    if (ioctl(root.fd, BTRFS_IOC_FS_INFO, &layout) < 0 || layout.num_devices != 1 || layout.max_id == 0)
        throw std::runtime_error("A single-device Btrfs root is required");
    member.devid = layout.max_id;
    if (ioctl(root.fd, BTRFS_IOC_DEV_INFO, &member) < 0 ||
        !std::memchr(member.path, 0, sizeof(member.path)) || member.path[0] != '/' ||
        stat(reinterpret_cast<const char *>(member.path), &info) < 0 || !S_ISBLK(info.st_mode))
        throw std::runtime_error("Cannot identify the Btrfs root device");
    return info.st_rdev;
}

inline std::optional<std::string> observe_fedora(std::string_view previous, std::string_view partuuid,
                                                 std::string_view boot_id) {
    constexpr char last_observation = static_cast<char>('0' + probe_limit);
    const std::string prefix = std::string(observation_schema) + std::string(partuuid) + '\n';
    unsigned observations = 0;
    if (previous.substr(0, prefix.size()) == prefix) {
        previous.remove_prefix(prefix.size());
        if (previous.size() != 39 || previous[36] != '\n' || previous[38] != '\n' ||
            previous[37] < '1' || previous[37] > last_observation)
            throw std::runtime_error("Invalid Fedora boot observation");
        observations = static_cast<unsigned>(previous[37] - '0');
        if (observations == probe_limit || previous.substr(0, 36) == boot_id) return std::nullopt;
    }
    return prefix + std::string(boot_id) + '\n' + std::to_string(observations + 1) + '\n';
}

} // namespace uke::boot_selector
