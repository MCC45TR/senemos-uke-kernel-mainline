// SPDX-License-Identifier: MIT
#pragma once

#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <linux/openat2.h>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <system_error>
#include <unistd.h>

namespace uke::session {

// A single authorized directory in the user's mounted media volume.
// Use one serialized broker per grant. No descriptor crosses to the guest.
class Documents {
public:
    enum class Access { read, create };
    static constexpr std::size_t chunkLimit = 1024 * 1024;

private:
    static void check(bool ok, const char* operation, int error = 0) {
        if (!ok) throw std::system_error(error ? error : errno, std::generic_category(), operation);
    }

    struct Handle {
        int fd;
        explicit Handle(int value) : fd(value) { check(fd >= 0, "open document"); }
        void reset() { if (fd >= 0) close(fd); fd = -1; }
        ~Handle() { reset(); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;

        struct stat info() const {
            struct stat s{};
            check(fstat(fd, &s) == 0, "stat document");
            return s;
        }
        std::string proc() const { return "/proc/self/fd/" + std::to_string(fd); }
    };

    struct Grant {
        Handle dir;
        Access access;
        std::set<Handle*> streams;
        Grant(int parent, Access mode)
            : dir(openat(parent, ".", O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC)), access(mode) {
            check(parent >= 0, "expected explicit directory descriptor", EINVAL);
            const auto s = dir.info();
            check(s.st_uid == geteuid() && !(s.st_mode & 0022), "expected owned directory", EACCES);
        }
        ~Grant() { for (auto* h : streams) h->reset(); }
    };

    struct Stream : Handle {
        std::weak_ptr<Grant> owner;
        Stream(const std::shared_ptr<Grant>& g, int value) : Handle(value), owner(g) {
            g->streams.insert(this);
        }
        ~Stream() {
            if (auto g = owner.lock()) g->streams.erase(this);
        }
    };
    std::shared_ptr<Grant> grant;

    static void validate(const std::string& name) {
        check(!name.empty() && name.size() <= 255 && name.front() != '.' &&
              name.find('/') == name.npos && name.find('\0') == name.npos,
              "expected one visible file name", EINVAL);
    }

    static int openRead(int parent, const std::string& name) {
        validate(name);
        open_how how{};
        how.flags = O_PATH | O_CLOEXEC;
        how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_XDEV;
        const Handle path(static_cast<int>(syscall(SYS_openat2, parent, name.c_str(), &how, sizeof how)));
        const auto s = path.info();
        check(S_ISREG(s.st_mode) && s.st_uid == geteuid() && s.st_nlink == 1, "private regular file required", EACCES);
        // Reopen the vetted inode, never the original directory entry.
        return open(path.proc().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    }

public:
    class Reader {
        Stream file;
        struct stat initial;

        void unchanged() const {
            const auto now = file.info();
            check(now.st_nlink == 1 && now.st_uid == geteuid() && now.st_size == initial.st_size &&
                  now.st_ctim.tv_sec == initial.st_ctim.tv_sec && now.st_ctim.tv_nsec == initial.st_ctim.tv_nsec,
                  "document changed", ESTALE);
        }
        friend class Documents;
        Reader(const std::shared_ptr<Grant>& g, const std::string& name)
            : file(g, openRead(g->dir.fd, name)), initial(file.info()) { unchanged(); }
    public:
        off_t size() const {
            check(!file.owner.expired(), "grant revoked", EACCES);
            unchanged();
            return initial.st_size;
        }
        std::size_t read(off_t offset, std::span<unsigned char> buffer) const {
            check(!file.owner.expired(), "grant revoked", EACCES);
            check(offset >= 0 && buffer.size() <= chunkLimit, "invalid read", EINVAL);
            unchanged();
            ssize_t count;
            do { count = pread(file.fd, buffer.data(), buffer.size(), offset); }
            while (count < 0 && errno == EINTR);
            check(count >= 0, "read document");
            unchanged();
            return static_cast<std::size_t>(count);
        }
    };

    class Creation {
        std::string name;
        Stream file;
        bool finished = false;

        friend class Documents;
        Creation(const std::shared_ptr<Grant>& g, const std::string& leaf)
            : name(leaf), file(g, openat(g->dir.fd, ".", O_TMPFILE | O_WRONLY | O_CLOEXEC, 0600)) {}
    public:
        void append(std::span<const unsigned char> data) {
            check(!finished && !file.owner.expired(), "write closed", EACCES);
            check(data.size() <= chunkLimit, "chunk too large", EINVAL);
            while (!data.empty()) {
                const auto n = write(file.fd, data.data(), data.size());
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) {
                    finished = true;
                    check(false, "write document", n == 0 ? EIO : errno);
                }
                data = data.subspan(static_cast<std::size_t>(n));
            }
        }

        void publish() {
            auto g = file.owner.lock();
            check(!finished && g, "write closed", EACCES);
            finished = true;
            check(fsync(file.fd) == 0, "sync document");
            check(linkat(AT_FDCWD, file.proc().c_str(), g->dir.fd, name.c_str(), AT_SYMLINK_FOLLOW) == 0,
                  "publish without replacement");
            check(fsync(g->dir.fd) == 0, "published but directory sync failed");
        }
    };

    Documents(int directory, Access mode) : grant(std::make_shared<Grant>(directory, mode)) {}
    Documents(const Documents&) = delete;
    Documents& operator=(const Documents&) = delete;
    void revoke() { grant.reset(); }
    Reader openDocument(const std::string& name) const {
        check(bool(grant), "grant revoked", EACCES);
        return Reader(grant, name);
    }
    Creation create(const std::string& name) const {
        check(grant && grant->access == Access::create, "creation denied", EACCES);
        validate(name);
        return Creation(grant, name);
    }
};
} // namespace uke::session
