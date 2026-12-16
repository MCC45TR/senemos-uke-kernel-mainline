/* SPDX-License-Identifier: MIT */
#include "unified-payload.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cerrno>
#include <elf.h>
#include <fcntl.h>
#include <map>
#include <sodium/crypto_hash_sha256.h>
#include <stdexcept>
#include <sys/stat.h>
#include <system_error>
#include <tuple>
#include <unistd.h>
#include <unordered_map>
#include <zlib.h>

namespace uke::boot {
namespace {

std::string_view as_string(std::span<const unsigned char> bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

bool all_zero(std::span<const unsigned char> bytes)
{
    return std::ranges::all_of(bytes, [](unsigned char byte) { return byte == 0; });
}

std::vector<unsigned char> read_payload(const char* path, std::size_t size)
{
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        throw std::system_error(errno, std::generic_category(), "open payload");
    struct File {
        int fd;
        ~File() { close(fd); }
    } file{fd};

    struct stat info {};
    if (fstat(fd, &info) < 0)
        throw std::system_error(errno, std::generic_category(), "stat payload");
    if (!S_ISREG(info.st_mode) || info.st_size != static_cast<off_t>(size))
        throw std::runtime_error("unexpected compressed payload size");

    std::vector<unsigned char> bytes(size);
    std::size_t offset = 0;
    while (offset < size) {
        const auto count = read(fd, bytes.data() + offset, size - offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            throw std::runtime_error("short compressed payload read");
        offset += static_cast<std::size_t>(count);
    }
    return bytes;
}

std::string sha256(std::span<const unsigned char> bytes)
{
    std::array<unsigned char, crypto_hash_sha256_BYTES> digest{};
    if (crypto_hash_sha256(digest.data(), bytes.data(), bytes.size()) != 0)
        throw std::runtime_error("SHA-256 failed");

    constexpr std::string_view hex = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (auto byte : digest) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::uint32_t hex_field(std::string_view bytes)
{
    std::uint32_t value = 0;
    const auto* end = bytes.data() + bytes.size();
    const auto [ptr, error] = std::from_chars(bytes.data(), end, value, 16);
    if (error != std::errc{} || ptr != end)
        throw std::runtime_error("invalid newc field");
    return value;
}

bool printable_path(std::string_view value)
{
    return !value.empty() && value.size() <= 4095 &&
        std::ranges::all_of(value, [](unsigned char byte) { return byte >= 32 && byte < 127; });
}

bool confined_path(std::string_view path, std::size_t parent_depth, bool symlink)
{
    if (!printable_path(path))
        return false;
    if (path.starts_with('/')) {
        if (!symlink)
            return false;
        parent_depth = 0;
        path.remove_prefix(1);
    }

    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto component = path.substr(0, slash);
        if (component.empty() || component.size() > 255)
            return false;
        if (component == "..") {
            if (!symlink || parent_depth == 0)
                return false;
            --parent_depth;
        } else if (component == ".") {
            if (!symlink)
                return false;
        } else {
            ++parent_depth;
        }
        if (slash == std::string_view::npos)
            return true;
        path.remove_prefix(slash + 1);
    }
    return symlink;
}

std::span<const unsigned char> take(std::span<const unsigned char> archive,
                                    std::size_t& cursor, std::size_t size)
{
    if (size > archive.size() - cursor)
        throw std::runtime_error("truncated newc entry");
    const auto bytes = archive.subspan(cursor, size);
    cursor += size;
    return bytes;
}

void align_entry(std::span<const unsigned char> archive, std::size_t& cursor)
{
    if (!all_zero(take(archive, cursor, (4 - cursor % 4) % 4)))
        throw std::runtime_error("nonzero newc padding");
}

void validate_entry(const Entry& entry)
{
    const auto type = entry.mode & S_IFMT;
    if ((entry.mode & ~(S_IFMT | 07777u)) != 0 || entry.links == 0 ||
        entry.uid == UINT32_MAX || entry.gid == UINT32_MAX)
        throw std::runtime_error("invalid newc metadata");
    if (type == S_IFCHR && entry.path == "dev/console" &&
        entry.rdev_major == 5 && entry.rdev_minor == 1 && entry.mode == (S_IFCHR | 0600) &&
        entry.uid == 0 && entry.gid == 0 && entry.links == 1 && entry.contents.empty())
        return;
    if (entry.rdev_major || entry.rdev_minor || (type != S_IFDIR && type != S_IFREG && type != S_IFLNK))
        throw std::runtime_error("unsupported newc entry type");
    if (type == S_IFDIR && !entry.contents.empty())
        throw std::runtime_error("directory contains newc data");
    if (type == S_IFLNK) {
        const auto depth = static_cast<std::size_t>(std::ranges::count(entry.path, '/'));
        auto target = as_string(entry.contents);
        // The kernel's generator includes a final NUL in a symlink body.
        if (target.ends_with('\0'))
            target.remove_suffix(1);
        if (entry.links != 1 || !confined_path(target, depth, true))
            throw std::runtime_error("invalid newc symlink at " + std::string(entry.path));
    }
}

void discard_android_device_prelude(std::vector<Entry>& entries)
{
    if (entries.size() < 2 || entries[0].path != "dev" || entries[1].path != "dev/null")
        return;

    // Android first stage mounts its own tmpfs on /dev and creates these nodes.
    // Retain the common console and leave device creation to Android init.
    struct Stub {
        std::string_view path;
        std::uint32_t type;
        std::uint32_t major;
        std::uint32_t minor;
    };
    constexpr Stub expected[]{
        {"dev", S_IFDIR, 0, 0},
        {"dev/null", S_IFCHR, 1, 3},
        {"dev/console", S_IFCHR, 5, 1},
        {"dev/urandom", S_IFCHR, 1, 9},
        {"dev/kmsg", S_IFCHR, 1, 11},
    };
    if (entries.size() < std::size(expected))
        throw std::runtime_error("truncated Android device prelude");
    for (std::size_t i = 0; i < std::size(expected); ++i) {
        const auto& entry = entries[i];
        const auto& stub = expected[i];
        if (entry.path != stub.path || entry.mode != (stub.type | 0755) ||
            entry.uid || entry.gid || entry.links != 1 || !entry.contents.empty() ||
            entry.rdev_major != stub.major || entry.rdev_minor != stub.minor)
            throw std::runtime_error("unexpected Android device prelude");
    }
    entries.erase(entries.begin(), entries.begin() + std::size(expected));
}

using Inode = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>;
using Paths = std::unordered_map<std::string_view, std::size_t>;

void validate_init(const std::vector<Entry>& entries, const Paths& paths, std::uint16_t machine)
{
    auto init = paths.find("init");
    if (init == paths.end())
        throw std::runtime_error("newc payload has no init");
    if (S_ISLNK(entries[init->second].mode)) {
        auto target = as_string(entries[init->second].contents);
        if (target.ends_with('\0'))
            target.remove_suffix(1);
        if (target.starts_with('/'))
            target.remove_prefix(1);
        init = paths.find(target);
        if (init == paths.end())
            throw std::runtime_error("payload init symlink does not name an archived entry");
    }
    const auto& init_entry = entries[init->second];
    if (!S_ISREG(init_entry.mode) || !(init_entry.mode & 0111))
        throw std::runtime_error("newc init is not an executable file");
    const auto bytes = init_entry.link_source.empty() ? init_entry.contents :
        entries[paths.at(init_entry.link_source)].contents;
    if (bytes.size() < sizeof(Elf64_Ehdr) || as_string(bytes.first(SELFMAG)) != ELFMAG ||
        bytes[EI_CLASS] != ELFCLASS64 || bytes[EI_DATA] != ELFDATA2LSB ||
        bytes[EI_VERSION] != EV_CURRENT ||
        ((bytes[18] | (static_cast<unsigned>(bytes[19]) << 8)) != machine) ||
        (bytes[16] != ET_DYN && bytes[16] != ET_EXEC) || bytes[17] != 0)
        throw std::runtime_error("payload init does not match the expected ELF ABI");
}

void validate_tree(std::vector<Entry>& entries,
                   const Paths& by_path)
{
    std::map<Inode, std::vector<std::size_t>> groups;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        const auto slash = entry.path.rfind('/');
        if (slash != std::string_view::npos) {
            const auto parent = by_path.find(entry.path.substr(0, slash));
            if (parent == by_path.end() || !S_ISDIR(entries[parent->second].mode))
                throw std::runtime_error("newc entry lacks a directory parent");
        }
        if (S_ISREG(entry.mode))
            groups[{entry.dev_major, entry.dev_minor, entry.inode}].push_back(index);
    }

    for (const auto& [inode, group] : groups) {
        const auto& first = entries[group.front()];
        if (group.size() != first.links)
            throw std::runtime_error("incomplete newc hardlink group");
        if (group.size() == 1)
            continue;

        std::size_t source = group.front();
        for (auto index : group) {
            auto& entry = entries[index];
            if (entry.links != first.links || entry.mode != first.mode ||
                entry.uid != first.uid || entry.gid != first.gid || entry.mtime != first.mtime)
                throw std::runtime_error("inconsistent newc hardlink metadata");
            if (!entry.contents.empty()) {
                if (source != index && !entries[source].contents.empty())
                    throw std::runtime_error("multiple bodies for one newc hardlink");
                source = index;
            }
        }
        for (auto index : group) {
            if (index != source)
                entries[index].link_source = entries[source].path;
        }
    }

}

} // namespace

std::string payload_sha256(std::span<const unsigned char> bytes)
{
    return sha256(bytes);
}

static std::vector<unsigned char> checked_payload(const char* path, const Payload& expected)
{
    if (expected.compressed_bytes == 0 || expected.compressed_bytes > max_compressed_bytes ||
        expected.archive_bytes == 0 || expected.archive_bytes > max_archive_bytes)
        throw std::runtime_error("payload exceeds archive size limits");
    auto compressed = read_payload(path, expected.compressed_bytes);
    if (sha256(compressed) != expected.sha256)
        throw std::runtime_error("payload SHA-256 mismatch");
    return compressed;
}

void verify_payload(const char* path, const Payload& expected)
{
    checked_payload(path, expected);
}

std::vector<unsigned char> load_payload(const char* path, const Payload& expected)
{
    auto compressed = checked_payload(path, expected);
    // One extra byte distinguishes the declared size from decompression overflow.
    std::vector<unsigned char> archive(expected.archive_bytes + 1);
    z_stream stream{};
    stream.next_in = compressed.data();
    stream.avail_in = static_cast<uInt>(compressed.size());
    stream.next_out = archive.data();
    stream.avail_out = static_cast<uInt>(archive.size());
    if (inflateInit2(&stream, MAX_WBITS + 16) != Z_OK)
        throw std::runtime_error("cannot initialize gzip decompressor");
    const int status = inflate(&stream, Z_FINISH);
    const bool valid = status == Z_STREAM_END && stream.avail_in == 0 &&
        stream.total_out == expected.archive_bytes;
    inflateEnd(&stream);
    if (!valid)
        throw std::runtime_error("invalid gzip payload or archive size");
    archive.resize(expected.archive_bytes);
    return archive;
}

std::vector<Entry> inspect_archive(std::span<const unsigned char> archive, std::uint16_t machine,
                                   Archive kind, std::size_t* trailer_offset)
{
    if (archive.empty() || archive.size() > max_archive_bytes)
        throw std::runtime_error("invalid newc archive size");
    std::vector<Entry> entries;
    std::size_t cursor = 0;
    while (cursor < archive.size()) {
        if (entries.size() >= 32768)
            throw std::runtime_error("too many newc entries");
        const auto entry_offset = cursor;
        const auto header = as_string(take(archive, cursor, 110));
        if (!header.starts_with("070701"))
            throw std::runtime_error("expected newc archive");
        std::array<std::uint32_t, 13> fields{};
        for (std::size_t index = 0; index < fields.size(); ++index)
            fields[index] = hex_field(header.substr(6 + index * 8, 8));
        const auto [ino, mode, uid, gid, links, mtime, size, dev_major, dev_minor,
                    rdev_major, rdev_minor, name_size, check] = fields;
        if (name_size < 2 || name_size > 4096 || check != 0)
            throw std::runtime_error("invalid newc name size or check field");

        auto path = as_string(take(archive, cursor, name_size));
        if (path.back() != '\0')
            throw std::runtime_error("unterminated newc pathname");
        // gen_init_cpio extends c_namesize with NUL bytes for aligned bodies.
        path = path.substr(0, path.find('\0'));
        if (!all_zero(archive.subspan(cursor - name_size + path.size(), name_size - path.size())))
            throw std::runtime_error("nonzero newc pathname padding");
        align_entry(archive, cursor);
        const auto contents = take(archive, cursor, size);
        align_entry(archive, cursor);
        if (path == "TRAILER!!!") {
            if (size || archive.size() - cursor >= 512 || !all_zero(archive.subspan(cursor)))
                throw std::runtime_error("data follows newc trailer");
            if (kind == Archive::android)
                discard_android_device_prelude(entries);
            Paths by_path;
            for (std::size_t index = 0; index < entries.size(); ++index) {
                const auto& entry = entries[index];
                validate_entry(entry);
                if ((entry.path == "." || entry.path == "dev") &&
                    (entry.mode != (S_IFDIR | 0755) || entry.uid || entry.gid))
                    throw std::runtime_error("payload root and /dev require root-owned mode 0755 directories");
                if (entry.path == "dev/console" && !S_ISCHR(entry.mode))
                    throw std::runtime_error("payload console must be a character device");
                if (!by_path.emplace(entry.path, index).second)
                    throw std::runtime_error("duplicate newc pathname");
            }
            validate_tree(entries, by_path);
            validate_init(entries, by_path, machine);
            if (trailer_offset)
                *trailer_offset = entry_offset;
            return entries;
        }
        if (path.starts_with("./"))
            path.remove_prefix(2);
        if ((path != "." && !confined_path(path, 0, false)) || path.ends_with('/') ||
            path == ".uke-dispatch" || path.starts_with(".uke-dispatch/") ||
            path == ".uke-init-next" || path.starts_with(".uke-init-next/") ||
            path == ".uke-boot-selection" || path.starts_with(".uke-boot-selection/"))
            throw std::runtime_error("invalid or reserved newc pathname");

        entries.push_back({path, contents, ino, mode, uid, gid, links, mtime, dev_major, dev_minor,
                           rdev_major, rdev_minor, {}});
    }
    throw std::runtime_error("missing newc trailer");
}

} // namespace uke::boot
