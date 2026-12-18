// SPDX-License-Identifier: MIT
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace uke::session::hosted {

// The broker authenticates all five packages before creating PID 1.
// These checks establish continuity across exec and the mount switch.
// An environment value alone never authorizes an alternate mount path.
class Bootstrap final {
    static constexpr auto key = "UKE_BOOTSTRAP_APEX";
    static constexpr const char* modules[] = {
        "com.android.runtime", "com.android.i18n", "com.android.tzdata",
        "com.android.virt", "com.android.hardware.graphics.composer"
    };
    struct File {
        int fd;
        explicit File(int base, const char* path, int flags = 0)
            : fd(openat(base, path, O_PATH | O_NOFOLLOW | O_CLOEXEC | flags)) {}
        ~File() { if (fd >= 0) close(fd); }
        File(const File&) = delete;
        File& operator=(const File&) = delete;
    };
    struct View {
        dev_t devices[1 + sizeof(modules) / sizeof(*modules)]{};
        ino_t inventory{};

        static bool check(int fd, long type, unsigned long extra = 0) {
            struct statfs fs{};
            struct statvfs flags{};
            const auto required = ST_RDONLY | ST_NOSUID | ST_NODEV | extra;
            return fd >= 0 && !fstatfs(fd, &fs) && fs.f_type == static_cast<decltype(fs.f_type)>(type) &&
                   !fstatvfs(fd, &flags) && (flags.f_flag & required) == required;
        }
        bool read(const char* path) {
            File root(AT_FDCWD, path, O_DIRECTORY);
            if (!check(root.fd, TMPFS_MAGIC, ST_NOEXEC)) return false;
            File list(root.fd, "apex-info-list.xml");
            struct stat st{};
            if (list.fd < 0 || fstat(list.fd, &st) || st.st_mode != (S_IFREG | 0644) ||
                    st.st_uid || st.st_gid || st.st_size <= 0 || st.st_size > 65536 ||
                    !check(list.fd, TMPFS_MAGIC, ST_NOEXEC)) return false;
            devices[0] = st.st_dev;
            inventory = st.st_ino;
            size_t used = 1;
            for (const auto* module : modules) {
                File dir(root.fd, module, O_DIRECTORY);
                if (!check(dir.fd, EXT4_SUPER_MAGIC) || fstat(dir.fd, &st)) return false;
                const auto device = st.st_dev;
                for (size_t i = 0; i < used; ++i)
                    if (devices[i] == device) return false;
                File manifest(dir.fd, "apex_manifest.pb");
                if (manifest.fd < 0 || fstat(manifest.fd, &st) || !S_ISREG(st.st_mode) ||
                        st.st_dev != device || !st.st_size || st.st_size > 65536) return false;
                devices[used++] = device;
            }
            return true;
        }
        bool matches(const View& other) const {
            return inventory == other.inventory &&
                   !memcmp(devices, other.devices, sizeof(devices));
        }
    } expected;
    bool selected = false;

    static bool isolated() {
        struct stat st{};
        return getpid() == 1 && !getuid() && !geteuid() && !getgid() && !getegid() &&
               prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 && !lstat("/dev/uke-host", &st) &&
               st.st_mode == (S_IFDIR | 0750) && !st.st_uid && st.st_gid == 1000;
    }

    // Canonical decimal encoding, independent of libc's dev_t typedef.
    bool identify(char (&token)[160]) {
        if (!isolated() || !expected.read("/bootstrap-apex")) return false;
        size_t pos = 0;
        for (auto id : expected.devices) {
            int n = snprintf(token + pos, sizeof(token) - pos, "%llu.",
                             static_cast<unsigned long long>(id));
            if (n <= 0 || size_t(n) >= sizeof(token) - pos) return false;
            pos += n;
        }
        int n = snprintf(token + pos, sizeof(token) - pos, "%llu",
                         static_cast<unsigned long long>(expected.inventory));
        return n > 0 && size_t(n) < sizeof(token) - pos;
    }
public:
    // Called only after the first stage successfully attached all endpoints.
    static bool publish() {
        Bootstrap view;
        char token[160];
        return !getenv(key) && view.identify(token) && !setenv(key, token, 1);
    }
    bool matchesPublished() {
        const char* value = getenv(key);
        char token[160];
        return value && identify(token) && !strcmp(token, value);
    }
    bool select(bool twoNamespaces) {
        if (selected) return false;
        const char* value = getenv(key);
        if (!value) {
            struct stat st{};
            return lstat("/dev/uke-host", &st) && errno == ENOENT;
        }
        selected = twoNamespaces && matchesPublished() && !unsetenv(key);
        return selected;
    }
    bool hosted() const { return selected; }
    bool attached() const {
        View original, active;
        return !selected || (isolated() && original.read("/bootstrap-apex") &&
               active.read("/apex") && expected.matches(original) && expected.matches(active));
    }
};
} // namespace uke::session::hosted
