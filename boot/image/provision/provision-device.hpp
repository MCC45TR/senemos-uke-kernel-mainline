// SPDX-License-Identifier: MIT
#pragma once

#include "../offline/io.hpp"
#include "gpt-metadata.hpp"

#include <filesystem>
#include <fcntl.h>
#include <linux/fs.h>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <termios.h>

namespace uke::provision {

namespace fs = std::filesystem;

struct File {
    explicit File(int descriptor) : fd(descriptor) {
        require(fd >= 0, "Cannot open provisioning input");
    }
    explicit File(const fs::path &path, int flags = O_RDONLY)
        : File(open(path.c_str(), flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) {}
    ~File() { close(fd); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    const int fd;
};

inline fs::path sysfs_block(dev_t device) {
    const auto number = std::to_string(major(device)) + ":" + std::to_string(minor(device));
    return fs::canonical(fs::path("/sys/dev/block") / number);
}

inline fs::path userdata_lun() {
    const auto userdata = fs::canonical("/dev/disk/by-partlabel/userdata");
    require(userdata.parent_path() == "/dev", "Unexpected userdata device path");
    struct stat info{};
    require(lstat(userdata.c_str(), &info) == 0 && S_ISBLK(info.st_mode), "Userdata block device is unavailable");
    const auto partition = sysfs_block(info.st_rdev);
    require(partition.string().find("/1d84000.ufshc/") != std::string::npos &&
            fs::is_regular_file(partition / "partition") &&
            offline::read((partition / "uevent").string()).find("\nPARTNAME=userdata\n") != std::string::npos,
            "The userdata device is outside the Uke UFS controller");
    return partition.parent_path();
}

inline std::string ufs_unit(const fs::path &parent) {
    for (const auto *name : {"wwid", "serial"}) {
        const auto value = offline::read((parent / "device" / name).string(), 512);
        const auto trimmed = offline::trim(value);
        if (trimmed.empty()) continue;
        const auto id = std::string(name) + ":" + std::string(trimmed);
        return digest(Bytes(id.begin(), id.end()));
    }
    throw std::runtime_error("The Uke UFS has no persistent unit identity");
}

inline Geometry verify_lun(int fd, const fs::path &parent) {
    struct stat info{};
    std::uint64_t bytes{};
    unsigned sector{};
    require(fstat(fd, &info) == 0 && S_ISBLK(info.st_mode) && sysfs_block(info.st_rdev) == parent &&
            ioctl(fd, BLKGETSIZE64, &bytes) == 0 && ioctl(fd, BLKSSZGET, &sector) == 0 &&
            userdata_lun() == parent, "Unable to verify the Uke UFS device");
    return geometry(bytes, sector);
}

inline void verify_profile(std::string_view expected, bool writer = false) {
    require(geteuid() == 0 && offline::compatible(offline::read("/sys/firmware/devicetree/base/compatible")) &&
            offline::boot_mode() == offline::BootMode::normal &&
            fs::is_regular_file("/etc/initrd-release"),
            "The Uke installation initramfs is required");
    std::istringstream cmdline(offline::read("/proc/cmdline"));
    unsigned profile = 0, target = 0, admitted = 0;
    std::array<unsigned, 3> cmd_state{}, bootconfig_state{};
    constexpr std::array<std::pair<std::string_view, std::string_view>, 3> lock_fields{{
        {"androidboot.flash.locked", "0"},
        {"androidboot.vbmeta.device_state", "unlocked"},
        {"androidboot.verifiedbootstate", "orange"},
    }};
    const auto check_lock = [&](std::string_view key, std::string_view value, auto &counts) {
        for (std::size_t i = 0; i < lock_fields.size(); ++i) {
            if (key == lock_fields[i].first)
                require(value == lock_fields[i].second && ++counts[i] == 1, "Invalid bootloader lock state");
        }
    };
    for (std::string word; cmdline >> word && word != "--";) {
        if (word.rfind("senemos.boot=", 0) == 0) {
            require(word == expected && ++profile == 1, "Unexpected Senemos boot profile");
        }
        if (!writer) continue;
        const auto match = [&](std::string_view key, std::string_view valid, unsigned &count) {
            if (word.rfind(key, 0) == 0)
                require(word == valid && ++count == 1, "Invalid provisioning target or bootloader state");
        };
        match("rd.systemd.unit=", "rd.systemd.unit=uke-provision-write.target", target);
        match("senemos.android_handoff=", "senemos.android_handoff=valid", admitted);
        const std::string_view setting(word);
        const auto equal = setting.find('=');
        if (equal != std::string_view::npos)
            check_lock(setting.substr(0, equal), setting.substr(equal + 1), cmd_state);
    }
    require(profile == 1, "The Senemos provisioning profile is required");
    if (!writer) return;
    std::istringstream bootconfig(offline::read("/proc/bootconfig"));
    for (std::string line; std::getline(bootconfig, line);) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const auto key = offline::trim(std::string_view(line).substr(0, eq));
        auto value = offline::trim(std::string_view(line).substr(eq + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value.remove_prefix(1);
            value.remove_suffix(1);
        }
        check_lock(key, value, bootconfig_state);
    }
    require(target == 1 && admitted == 1 && (cmd_state[2] || bootconfig_state[2]) &&
            (cmd_state[0] || cmd_state[1] || bootconfig_state[0] || bootconfig_state[1]),
            "The dedicated GPT target and a verified unlocked bootloader are required");
}

inline void raw_serial() {
    termios settings{};
    require(tcgetattr(STDIN_FILENO, &settings) == 0, "The provisioning serial TTY is required");
    cfmakeraw(&settings);
    require(tcsetattr(STDIN_FILENO, TCSANOW, &settings) == 0, "Cannot set raw serial mode");
}

} // namespace uke::provision
