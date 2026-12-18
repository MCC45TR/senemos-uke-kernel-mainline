// SPDX-License-Identifier: MIT
#pragma once

#include "android-idle.hpp"
#include "android-super.hpp"

#include <openssl/evp.h>

namespace uke::provision {

using lp::SuperExtent;

inline auto read_super(int fd, std::uint64_t capacity, unsigned slot) {
    return lp::read_super(fd, capacity, slot, read_at, SHA256);
}

constexpr std::array<std::string_view, 5> android_physical{
    "dtbo", "init_boot", "vendor_boot", "recovery", "vbmeta_system",
};
constexpr std::array<std::string_view, 7> android_logical{
    "odm", "product", "system", "system_dlkm", "system_ext", "vendor", "vendor_dlkm",
};

inline std::string hash_android_prefix(int fd, const std::vector<SuperExtent> &extents, std::uint64_t wanted) {
    require(wanted > 0 && wanted <= 32ULL * 1024 * 1024 * 1024, "Invalid Android image length");
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(hash && EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) == 1, "Cannot start Android image digest");
    const Bytes zero(256 * 1024, 0);
    for (const auto &extent : extents) {
        const auto bytes = std::min(extent.size, wanted);
        for (std::uint64_t done = 0; done < bytes;) {
            const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(zero.size(), bytes - done));
            if (extent.zero) {
                require(EVP_DigestUpdate(hash.get(), zero.data(), count) == 1, "Cannot hash Android zero extent");
            } else {
                const auto chunk = read_at(fd, extent.offset + done, count);
                require(EVP_DigestUpdate(hash.get(), chunk.data(), chunk.size()) == 1, "Cannot hash Android image");
            }
            done += count;
        }
        wanted -= bytes;
        if (wanted == 0) break;
    }
    require(wanted == 0, "Installed Android partition is smaller than the reviewed image");
    std::array<unsigned char, SHA256_DIGEST_LENGTH> result{};
    require(EVP_DigestFinal_ex(hash.get(), result.data(), nullptr) == 1, "Cannot finish Android image digest");
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    for (const auto byte : result) {
        encoded += digits[byte >> 4];
        encoded += digits[byte & 15];
    }
    return encoded;
}

inline std::string disk_controller(fs::path sysfs) {
    for (; sysfs.has_relative_path(); sysfs = sysfs.parent_path()) {
        if (sysfs.filename() == "1d84000.ufshc") return sysfs.string();
    }
    throw std::runtime_error("Android partition is outside the Uke UFS controller");
}

struct AndroidBlock {
    AndroidBlock(const std::string &label, const fs::path &lun)
        : device(fs::canonical(fs::path("/dev/disk/by-partlabel") / label)),
          input(device, O_RDONLY | O_EXCL) {
        struct stat info{};
        require(device.parent_path() == "/dev" && fstat(input.fd, &info) == 0 && S_ISBLK(info.st_mode) &&
                ioctl(input.fd, BLKGETSIZE64, &capacity) == 0 && capacity > 0 && capacity <= max_disk,
                "Cannot open the installed Android partition");
        const auto sysfs = sysfs_block(info.st_rdev);
        require(disk_controller(sysfs) == disk_controller(lun) && sysfs.filename() == device.filename() &&
                fs::is_regular_file(sysfs / "partition"), "Android block device does not match the captured UFS");
        const auto entry = "\nPARTNAME=" + label + "\n";
        unsigned matches = 0;
        for (const auto &item : fs::directory_iterator("/sys/class/block")) {
            if (offline::read((item.path() / "uevent").string()).find(entry) != std::string::npos) ++matches;
        }
        require(matches == 1 && offline::read((sysfs / "uevent").string()).find(entry) != std::string::npos,
                "Android GPT partition label does not resolve uniquely");
    }
    std::uint64_t capacity{};
    fs::path device;
    File input;
};

inline void verify_capture_slot(std::string_view slot) {
    const auto expected = "_" + std::string(slot);
    std::istringstream cmdline(offline::read("/proc/cmdline"));
    unsigned command_matches = 0, bootconfig_matches = 0;
    static constexpr std::string_view option = "androidboot.slot_suffix=";
    for (std::string word; cmdline >> word && word != "--";) {
        if (word.compare(0, option.size(), option) == 0)
            require(++command_matches == 1 && word.substr(option.size()) == expected,
                    "Bootloader argument identifies a different Android slot");
    }
    std::istringstream bootconfig(offline::read("/proc/bootconfig"));
    for (std::string line; std::getline(bootconfig, line);) {
        const auto equal = line.find('=');
        if (equal == std::string::npos || offline::trim(std::string_view(line).substr(0, equal)) !=
                                              "androidboot.slot_suffix") continue;
        const auto value = offline::trim(std::string_view(line).substr(equal + 1));
        require(++bootconfig_matches == 1 && value == "\"" + expected + "\"",
                "Boot configuration identifies a different Android slot");
    }
    require(command_matches || bootconfig_matches, "Bootloader supplied no Android slot identity");
}

} // namespace uke::provision
