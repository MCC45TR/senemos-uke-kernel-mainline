// SPDX-License-Identifier: MIT
// PC only. Receive one Zstandard frame of offline e2image -ra data,
// or measure and rehearse an offline restore of the verified raw backup.
// The expected length and digest must come from an independent measurement.
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <openssl/evp.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zstd.h>
#ifdef UKE_FEDORA_TLS
#include "../../boot/image/provision/fedora-channel.hpp"
#include "fedora-backup-gpt.hpp"
#include <sys/file.h>
#include <sys/wait.h>
#endif

namespace {
#ifdef UKE_FEDORA_TLS
std::unique_ptr<uke::transfer::Channel> channel;
#endif
constexpr std::uint64_t gib = 1ULL << 30;
constexpr std::size_t block = 4096;
constexpr std::size_t batch = 1 << 20;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

std::uint64_t size_arg(std::string_view value) {
    std::uint64_t bytes{};
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, bytes);
    require(result.ec == std::errc{} && result.ptr == end && bytes && bytes <= 512 * gib &&
            bytes % block == 0, "Expected a positive 4 KiB aligned size up to 512 GiB");
    return bytes;
}

void space(int fd, std::uint64_t required) {
    struct statvfs st{};
    require(fstatvfs(fd, &st) == 0 && st.f_frsize &&
            st.f_bavail > (required + 8 * gib) / st.f_frsize, "Insufficient space and recovery reserve");
}

ssize_t input(void* buffer, std::size_t length) {
#ifdef UKE_FEDORA_TLS
    if (channel) return static_cast<ssize_t>(channel->read(buffer, length));
#endif
    ssize_t got;
    do { got = read(STDIN_FILENO, buffer, length); } while (got < 0 && errno == EINTR);
    require(got >= 0, "Cannot read transfer");
    return got;
}

bool zero_block(const unsigned char* data) {
    static constexpr std::array<unsigned char, block> empty{};
    return std::memcmp(data, empty.data(), block) == 0;
}

struct SparseFile {
    int fd;
    std::uint64_t limit, stored = 0, offset = 0, next_check = 0;

    void append(const unsigned char* data, std::size_t size) {
        require(size % block == 0, "Partial final block");
        std::size_t start = 0;
        for (std::size_t i = 0; i <= size; i += block) {
            if (i < size && !zero_block(data + i)) continue;
            if (start < i) {
                require(i - start <= limit - stored, "Nonzero data exceeds the backup budget");
                if (stored >= next_check) {
                    space(fd, limit - stored);
                    next_check = stored + 64 * batch;
                }
                stored += i - start;
                while (start < i) {
                    const auto n = pwrite(fd, data + start, i - start, static_cast<off_t>(offset + start));
                    if (n < 0 && errno == EINTR) continue;
                    require(n > 0, "Writing backup failed");
                    start += static_cast<std::size_t>(n);
                }
            }
            start = i + block;
        }
        offset += size;
    }
};

#ifdef UKE_FEDORA_TLS
template<class Inspect>
void with_backup(const char* path, std::uint64_t bytes, Inspect inspect) {
    const int handle = open(path, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    struct stat before{}, after{};
    require(handle >= 0 && fstat(handle, &before) == 0 && S_ISREG(before.st_mode) &&
            before.st_uid == geteuid() && (before.st_mode & 07777) == 0400 && before.st_nlink == 1 &&
            before.st_size == static_cast<off_t>(bytes), "Expected a sealed backup matching userdata size");
    const auto source = "/proc/self/fd/" + std::to_string(handle);
    const int fd = open(source.c_str(), O_RDONLY | O_CLOEXEC);
    require(fd >= 0 && flock(fd, LOCK_SH | LOCK_NB) == 0, "Backup unavailable or locked");
    inspect(fd);
    require(lstat(path, &after) == 0 && after.st_dev == before.st_dev && after.st_ino == before.st_ino &&
            after.st_size == before.st_size && after.st_ctim.tv_sec == before.st_ctim.tv_sec &&
            after.st_ctim.tv_nsec == before.st_ctim.tv_nsec, "Backup changed during inspection");
    close(fd);
    close(handle);
}

// Write the entire logical image to a new regular file. No reflinks or
// copy_file_range, no mounting, no writes to an existing file or device.
void restore(SparseFile& image, int fd, std::uint64_t bytes) {
    auto raw = std::make_unique<unsigned char[]>(batch);
    while (image.offset < bytes) {
        const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(batch, bytes - image.offset));
        const auto n = pread(fd, raw.get(), size, static_cast<off_t>(image.offset));
        if (n < 0 && errno == EINTR) continue;
        require(n == static_cast<ssize_t>(size), "Incomplete restore input");
        image.append(raw.get(), size);
    }
}

// Check the anonymous destination before publication. Give e2fsck only
// a read-only image handle and suppress path-bearing filesystem diagnostics.
void check_restore(const std::string& source) {
    const auto child = fork();
    require(child >= 0, "Cannot start filesystem check");
    if (!child) {
        const int input = open(source.c_str(), O_RDONLY);
        const int sink = open("/dev/null", O_RDWR);
        if (input < 3 || sink < 3 || dup2(sink, 0) < 0 || dup2(sink, 1) < 0 ||
            dup2(sink, 2) < 0 || dup2(input, 3) < 0) _exit(126);
        execl("/usr/sbin/e2fsck", "e2fsck", "-fn", "/proc/self/fd/3", nullptr);
        _exit(127);
    }
    int status{};
    pid_t result;
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    require(result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "Restored filesystem did not pass read-only e2fsck");
}
#endif

void receive(SparseFile& image, std::uint64_t bytes) {
    std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> decoder(ZSTD_createDCtx(), ZSTD_freeDCtx);
    require(decoder && !ZSTD_isError(ZSTD_DCtx_setParameter(decoder.get(), ZSTD_d_windowLogMax, 26)),
            "Cannot bound the Zstandard decoder");
    std::array<unsigned char, 131072> compressed{};
    auto raw = std::make_unique<unsigned char[]>(batch);
    ZSTD_outBuffer out{raw.get(), batch, 0};
    std::size_t remaining = 1;
    while (remaining) {
        const auto count = input(compressed.data(), compressed.size());
        require(count > 0, "Truncated Zstandard frame");
        ZSTD_inBuffer in{compressed.data(), static_cast<std::size_t>(count), 0};
        while (in.pos < in.size) {
            remaining = ZSTD_decompressStream(decoder.get(), &out, &in);
            require(!ZSTD_isError(remaining), "Invalid Zstandard stream");
            require(image.offset + out.pos <= bytes, "Oversized filesystem");
            if (!remaining || out.pos == batch) {
                image.append(raw.get(), out.pos);
                out.pos = 0;
            }
            if (!remaining) {
                require(in.pos == in.size && input(compressed.data(), 1) == 0, "Trailing data after frame");
                break;
            }
        }
    }
    require(image.offset == bytes, "Wrong expanded length");
}

std::string readback(int fd, std::uint64_t bytes, std::uint64_t* nonzero = nullptr) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(hash && EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) == 1, "SHA-256 unavailable");
    auto raw = std::make_unique<unsigned char[]>(batch);
    for (std::uint64_t offset = 0; offset < bytes;) {
        const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(batch, bytes - offset));
        const auto got = pread(fd, raw.get(), size, static_cast<off_t>(offset));
        if (got < 0 && errno == EINTR) continue;
        require(got == static_cast<ssize_t>(size), "Incomplete backup readback");
        if (nonzero) {
            for (std::size_t i = 0; i < size; i += block)
                if (!zero_block(raw.get() + i)) *nonzero += block;
        }
        if (!offset) {
            const auto* sb = raw.get() + 1024;
            const auto word = [sb](std::size_t at) {
                std::uint64_t value = 0;
                for (unsigned i = 0; i < 4; ++i)
                    value |= std::uint64_t(sb[at + i]) << (8 * i);
                return value;
            };
            constexpr std::array<char, 16> label{'U','K','E','_','L','I','N','U','X'};
            require(sb[56] == 0x53 && sb[57] == 0xef && sb[58] == 1 && sb[59] == 0 &&
                    !(sb[96] & 4) && word(24) == 2 && word(4) == bytes / block && !word(0x150) &&
                    !std::memcmp(sb + 120, label.data(), label.size()),
                    "Expected clean UKE_LINUX ext4 with 4 KiB blocks");
        }
        require(EVP_DigestUpdate(hash.get(), raw.get(), size) == 1, "Hash update failed");
        offset += size;
    }
    std::array<unsigned char, 32> digest{};
    unsigned length = 0;
    require(EVP_DigestFinal_ex(hash.get(), digest.data(), &length) == 1 && length == digest.size(),
            "Hash finalization failed");
    std::string result;
    constexpr char digits[] = "0123456789abcdef";
    for (auto c : digest) { result += digits[c >> 4]; result += digits[c & 15]; }
    return result;
}
} // namespace

int main(int argc, char** argv) try {
    std::uint64_t bytes = 0;
    std::string expected;
    const char* backup = nullptr;
#ifdef UKE_FEDORA_TLS
    if (argc == 4 && std::string_view(argv[1]) == "--inspect-gpt") {
        require(geteuid() != 0, "Use an unprivileged account");
        const auto request = uke::transfer::backup_request(argv[2], argv[3]);
        std::cout << "userdata_bytes=" << request.bytes << "\nsnapshot_sha256=" << request.snapshot << '\n';
        return 0;
    }
    const char* pairing = nullptr;
    if (argc > 1 && std::string_view(argv[1]) == "--measure-gpt") {
        require(argc == 6, "Usage: --measure-gpt CAPTURE CAPTURE_SHA256 BACKUP BACKUP_SHA256");
        require(geteuid() != 0, "Use an unprivileged account");
        bytes = uke::transfer::backup_request(argv[2], argv[3]).bytes;
        expected = argv[5];
        require(bytes && bytes <= 512 * gib && bytes % block == 0 && expected.size() == 64 &&
                expected.find_first_not_of("0123456789abcdef") == std::string::npos,
                "Invalid measurement length or digest");
        // Never infer the transfer budget from compressed or shared extents.
        std::uint64_t nonzero = 0;
        with_backup(argv[4], bytes, [&](int fd) {
            require(readback(fd, bytes, &nonzero) == expected, "Backup SHA-256 mismatch");
            check_restore("/proc/self/fd/" + std::to_string(fd));
        });
        std::cout << "userdata_bytes=" << bytes << "\nrestore_nonzero_bytes=" << nonzero
                  << "\nreserve_bytes=" << 8 * gib << '\n';
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--restore-gpt") {
        require(argc == 8, "Usage: --restore-gpt CAPTURE CAPTURE_SHA256 BACKUP BACKUP_SHA256 "
                           "MAX_NONZERO_BYTES PRIVATE_DIRECTORY");
        require(geteuid() != 0, "Use an unprivileged account");
        bytes = uke::transfer::backup_request(argv[2], argv[3]).bytes;
        require(bytes <= 512 * gib, "Unsupported restore size");
        backup = argv[4];
        expected = argv[5];
        argv += 3;
        argc -= 3;
    } else if (argc == 7 && (std::string_view(argv[1]) == "--paired" || std::string_view(argv[1]) == "--paired-gpt")) {
        require(geteuid() != 0, "Use an unprivileged account");
        if (std::string_view(argv[1]) == "--paired-gpt") {
            const auto request = uke::transfer::backup_request(argv[3], argv[4]);
            bytes = request.bytes;
            expected = request.snapshot;
        }
        pairing = argv[2];
        argv += 2;
        argc -= 2;
    }
#endif
    require(argc == 5 && geteuid() != 0,
            "Usage: receive-fedora-dualboot BYTES SHA256 MAX_NONZERO_BYTES PRIVATE_DIRECTORY < BACKUP.zst");
    if (!bytes) {
        bytes = size_arg(argv[1]);
        expected = argv[2];
    }
    const auto limit = size_arg(argv[3]);
    require(limit <= bytes && expected.size() == 64 && expected.find_first_not_of("0123456789abcdef") ==
            std::string_view::npos, "Invalid transfer limits or digest");
    const int dir = open(argv[4], O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    struct stat info{};
    require(dir >= 0 && fstat(dir, &info) == 0 && info.st_uid == geteuid() &&
            (info.st_mode & 07777) == 0700, "Expected an owned private directory");
    const char* name = backup ? "restored.ext4" : "fedora.ext4";
    require(fstatat(dir, name, &info, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT, "Destination exists");
    space(dir, limit);
    const int fd = openat(dir, ".", O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
    require(fd >= 0, "Anonymous regular file required");
    SparseFile image{fd, limit};
#ifdef UKE_FEDORA_TLS
    if (pairing) {
        // The input pin identifies the reviewed GPT. The offline source
        // supplies the independent first-pass digest inside mutual TLS.
        channel = std::make_unique<uke::transfer::Channel>(pairing, false);
        channel->send("UKE-FEDORA-1 " + std::to_string(bytes) + " " + expected + "\n");
        expected = channel->line();
        require(expected.size() == 64 && expected.find_first_not_of("0123456789abcdef") ==
                std::string::npos, "Invalid first-pass digest");
    }
    if (backup) with_backup(backup, bytes, [&](int source) { restore(image, source, bytes); });
    else
#endif
        receive(image, bytes);
#ifdef UKE_FEDORA_TLS
    if (channel) channel->finish();
#endif
    require(ftruncate(fd, static_cast<off_t>(bytes)) == 0 && fchmod(fd, 0400) == 0 && fsync(fd) == 0,
            "Cannot seal backup");
    require(readback(fd, bytes) == expected, "Backup SHA-256 mismatch");
    space(dir, 0);
    const auto source = "/proc/self/fd/" + std::to_string(fd);
#ifdef UKE_FEDORA_TLS
    if (backup) check_restore(source);
#endif
    require(linkat(AT_FDCWD, source.c_str(), dir, name, AT_SYMLINK_FOLLOW) == 0, "Cannot publish backup");
    require(fsync(dir) == 0, "Published backup directory sync failed");
    std::cout << expected << "  " << name << '\n';
    std::cout << (backup ? "Verified offline restore bytes=" : "Verified transfer bytes=")
              << bytes << " nonzero=" << image.stored << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
