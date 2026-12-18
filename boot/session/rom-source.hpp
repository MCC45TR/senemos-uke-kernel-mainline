// SPDX-License-Identifier: MIT
#pragma once

#include "rom-root.hpp"
#include <linux/openat2.h>
#include <openssl/evp.h>
#include <sys/syscall.h>
#include <utility>

namespace uke::session::rom {
namespace detail {
inline void authenticate(std::string_view data, std::string_view expected) {
    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned length = 0;
    if (expected.size() != 64 ||
            !EVP_Digest(data.data(), data.size(), hash, &length, EVP_sha256(), nullptr) || length != 32)
        throw std::invalid_argument("invalid Android release pin");
    constexpr char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < length; ++i)
        if (expected[2*i] != digits[hash[i] >> 4] || expected[2*i+1] != digits[hash[i] & 15])
            throw std::invalid_argument("Android release digest mismatch");
}

// Inspect the inode before opening for I/O. Reject links, nested mounts
// and special files, even when the enclosing package is being replaced.
inline frames::Fd regular(int directory, const std::string& name, uint64_t size = 0,
                          off_t limit = 32 << 20) {
    open_how how{};
    how.flags = O_PATH | O_CLOEXEC;
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
    frames::Fd pin(syscall(SYS_openat2, directory, name.c_str(), &how, sizeof(how)));
    struct stat st{};
    checked(pin.value >= 0 && !fstat(pin.value, &st), "pin Android release input");
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_size < 1 ||
            (size && uint64_t(st.st_size) != size) || (!size && st.st_size > limit))
        throw std::invalid_argument("invalid Android release input");
    const auto path = "/proc/self/fd/" + std::to_string(pin.value);
    frames::Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC));
    checked(fd.value >= 0, "open Android release input");
    return fd;
}

inline std::string initBytes(int dir, const char* path, const std::string& digest) {
    auto file = regular(dir, path);
    struct stat st{};
    checked(!fstat(file.value, &st), "stat Android init");
    if (st.st_size < 64 || st.st_size > (32 << 20)) throw std::invalid_argument("invalid init size");
    std::string bytes(st.st_size, '\0');
    if (pread(file.value, bytes.data(), bytes.size(), 0) != st.st_size)
        throw std::runtime_error("incomplete Android init");
    authenticate(bytes, digest);
    if (bytes.compare(0, 6, "\177ELF\002\001") || uint8_t(bytes[18]) != 183 || bytes[19])
        throw std::invalid_argument("expected ARM64 Android init");
    return bytes;
}
} // namespace detail

// The trusted host supplies the approved name and exact layout digest
// together. Neither value comes from the candidate ROM or an app.
class Source final {
    const std::string name;
    const Layout layout;
    std::array<frames::Fd, roles.size()> images;
    const std::string init;
    static Layout verify(std::string_view record, std::string_view id, std::string_view digest) {
        if (record.size() > 2048) throw std::invalid_argument("oversized Android layout");
        detail::authenticate(record, digest);
        return Layout(record, id);
    }
public:
    Source(int dir, std::string_view selected, std::string_view approved, std::string_view record)
        : name(selected), layout(verify(record, name, approved)),
          init(detail::initBytes(dir, "ramdisk/init", layout.firstInit())) {
        for (size_t i = 0; i < images.size(); ++i) {
            auto fd = detail::regular(dir, std::string(roles[i]) + ".img", layout.at(i).bytes);
            images[i].reset(std::exchange(fd.value, -1));
        }
    }
    const std::string& id() const { return name; }
    std::string_view firstStage() const { return init; }

    // Only call in the trusted broker's private staging namespace.
    // Verify the second stage through dm-verity before exporting the tree.
    frames::Fd root(const std::string& scratch) const {
        std::array<frames::Fd, roles.size()> loops;
        std::array<int, roles.size()> devices{};
        for (size_t i = 0; i < images.size(); ++i) {
            auto block = detail::loop(images[i].value);
            devices[i] = block.value;
            loops[i].reset(std::exchange(block.value, -1));
        }
        auto tree = assemble(layout, devices, scratch);
        detail::initBytes(tree.value, "system/bin/init", layout.secondInit());
        return tree;
    }
};
} // namespace uke::session::rom
