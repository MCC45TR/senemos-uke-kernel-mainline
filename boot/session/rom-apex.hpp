// SPDX-License-Identifier: MIT
#pragma once

#include "rom-source.hpp"

namespace uke::session::rom {
namespace apex {
// Only the factory bootstrap set for this PenguinOS profile. Every
// package is inside an already authenticated read-only dm-verity mount.
struct Module {
    const char* name;
    const char* file;
    bool vendor = false;
};
inline constexpr Module modules[] = {
    {"com.android.runtime", "com.android.runtime.apex"},
    {"com.android.i18n", "com.android.i18n.apex"},
    {"com.android.tzdata", "com.android.tzdata.apex"},
    {"com.android.virt", "com.android.virt.apex"},
    {"com.android.hardware.graphics.composer",
     "com.android.hardware.graphics.composer.drm_hwcomposer.apex", true},
};

// Accept only the aligned, stored first ZIP entry emitted by this build.
// The enclosing partition pin covers the header, padding and payload.
inline uint32_t payloadSize(const std::array<unsigned char, 46>& header, uint64_t bytes) {
    auto u16 = [&](int i) { return uint32_t(header[i]) | (uint32_t(header[i+1]) << 8); };
    auto u32 = [&](int i) { return u16(i) | (u16(i+2) << 16); };
    const auto size = u32(18);
    if (u32(0) != 0x04034b50 || u16(4) != 10 || u16(6) != 0x800 || u16(8) ||
            size < 4096 || size % 4096 || size != u32(22) || uint64_t(size) + 4096 >= bytes ||
            u16(26) != 16 || 46 + u16(28) != 4096 ||
            memcmp(header.data() + 30, "apex_payload.img", 16))
        throw std::invalid_argument("unsupported bootstrap APEX packaging");
    return size;
}

// Restricted ApexManifest wire format. This profile has no custom
// versionName or shared Apex libs. Refuse unhandled fields or duplicates.
inline int64_t version(std::string_view data, const Module& module) {
    auto number = [&]() -> uint64_t {
        uint64_t value = 0;
        for (unsigned shift = 0; shift < 63 && !data.empty(); shift += 7) {
            const unsigned char c = data.front();
            data.remove_prefix(1);
            value |= uint64_t(c & 127) << shift;
            if (!(c & 128)) {
                if (shift && !c) break;
                return value;
            }
        }
        throw std::invalid_argument("invalid APEX manifest integer");
    };
    auto field = [&]() {
        auto length = number();
        if (length > data.size()) throw std::invalid_argument("truncated APEX manifest");
        auto bytes = data.substr(0, length);
        data.remove_prefix(length);
        return bytes;
    };
    if (number() != 10 || field() != module.name || number() != 16)
        throw std::invalid_argument("unexpected bootstrap APEX identity");
    const auto code = number();
    bool vendor = false;
    while (!data.empty()) {
        auto tag = number();
        if (tag == 58 || tag == 66 || tag == 74) {
            field(); // Native library declarations.
        } else if (tag == 120 && !vendor && number() == 1) {
            vendor = true;
        } else {
            throw std::invalid_argument("unsupported bootstrap APEX manifest");
        }
    }
    if (!code || vendor != module.vendor)
        throw std::invalid_argument("unexpected bootstrap APEX profile");
    return code;
}

inline std::string attach(int partition, const Module& module, const std::string& directory) {
    const auto relative = std::string("apex/") + module.file;
    auto file = detail::regular(partition, relative, 0, 128 << 20);
    std::array<unsigned char, 46> header{};
    struct stat st{};
    detail::checked(!fstat(file.value, &st) &&
                    pread(file.value, header.data(), header.size(), 0) == ssize_t(header.size()),
                    "read bootstrap APEX");
    const auto size = payloadSize(header, st.st_size);
    auto loop = detail::loop(file.value, 4096, size);
    uint64_t actual = 0;
    detail::checked(!fstat(loop.value, &st) && S_ISBLK(st.st_mode) &&
                    !ioctl(loop.value, BLKGETSIZE64, &actual) && actual == size,
                    "check APEX payload extent");
    auto tree = detail::readOnlyExt4(loop.value, st.st_rdev);
    auto manifest = detail::regular(tree.value, "apex_manifest.pb", 0, 65536);
    detail::checked(!fstat(manifest.value, &st), "stat APEX manifest");
    std::string data(st.st_size, '\0');
    detail::checked(pread(manifest.value, data.data(), data.size(), 0) == st.st_size,
                    "read APEX manifest");
    const auto code = std::to_string(version(data, module));
    const auto active = directory + "/" + module.name, factory = active + "@" + code;
    detail::checked(!mkdir(factory.c_str(), 0755) && !mkdir(active.c_str(), 0755) &&
                    !move_mount(tree.value, "", AT_FDCWD, factory.c_str(), MOVE_MOUNT_F_EMPTY_PATH) &&
                    !mount(factory.c_str(), active.c_str(), nullptr, MS_BIND, nullptr),
                    "attach factory APEX");
    const auto path = (module.vendor ? "/vendor/" : "/system/") + relative;
    return std::string("  <apex-info moduleName=\"") + module.name + "\" modulePath=\"" + path +
           "\" preinstalledModulePath=\"" + path + "\" versionCode=\"" + code +
           "\" versionName=\"\" isFactory=\"true\" isActive=\"true\" provideSharedApexLibs=\"false\""
           " partition=\"" + (module.vendor ? "VENDOR" : "SYSTEM") + "\"/>\n";
}
} // namespace apex

// Broker only. Use Source::root directly. Keep the bootstrap tree
// separate from /apex, which Android uses for the post-data namespace.
inline frames::Fd bootstrapRoot(const Source& source, const std::string& scratch) {
    auto verified = source.root(scratch);
    auto stage = detail::staging(scratch);
    detail::checked(!move_mount(verified.value, "", stage.value, "",
                    MOVE_MOUNT_F_EMPTY_PATH | MOVE_MOUNT_T_EMPTY_PATH), "stage Android for APEX");
    struct Cleanup {
        const char* path;
        ~Cleanup() { if (path) umount2(path, MNT_DETACH | UMOUNT_NOFOLLOW); }
    } cleanup{scratch.c_str()};
    const auto directory = scratch + "/bootstrap-apex";
    struct stat st{};
    constexpr auto flags = MS_NOEXEC | MS_NOSUID | MS_NODEV;
    detail::checked(!lstat(directory.c_str(), &st) && S_ISDIR(st.st_mode) &&
                    !mount("tmpfs", directory.c_str(), "tmpfs", flags, "size=256k,mode=0755"),
                    "create bootstrap APEX directory");
    frames::Fd system(openat(verified.value, "system", O_DIRECTORY | O_PATH | O_NOFOLLOW | O_CLOEXEC));
    frames::Fd vendor(openat(verified.value, "vendor", O_DIRECTORY | O_PATH | O_NOFOLLOW | O_CLOEXEC));
    detail::checked(system.value >= 0 && vendor.value >= 0, "open APEX partitions");
    std::string xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<apex-info-list>\n";
    for (auto& module : apex::modules)
        xml += apex::attach(module.vendor ? vendor.value : system.value, module, directory);
    xml += "</apex-info-list>\n";
    frames::Fd list(open((directory + "/apex-info-list.xml").c_str(),
                         O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644));
    detail::checked(list.value >= 0 && !fchmod(list.value, 0644) &&
                    write(list.value, xml.data(), xml.size()) == ssize_t(xml.size()),
                    "write bootstrap APEX inventory");
    list.reset();
    detail::checked(!mount(nullptr, directory.c_str(), nullptr, flags | MS_REMOUNT | MS_RDONLY,
                           "mode=0755"), "seal bootstrap APEX inventory");
    frames::Fd result(open_tree(AT_FDCWD, scratch.c_str(), OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC |
                                AT_RECURSIVE));
    detail::checked(result.value >= 0 &&
                    !umount2(scratch.c_str(), MNT_DETACH | UMOUNT_NOFOLLOW), "detach bootstrap root");
    cleanup.path = nullptr;
    return result;
}
} // namespace uke::session::rom
