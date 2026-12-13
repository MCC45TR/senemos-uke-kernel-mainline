// SPDX-License-Identifier: GPL-2.0-only
// The only long-lived Uke metadata is a wrapped key in the LUKS2 token.
// No fallback to an unencrypted mapping, user-selected KDF or software key.
#include "uke-luks.h"
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string_view>
#ifdef UKE_HWKM_OFFLINE
#include "offline.h"
#endif

// Stable libcryptsetup.so.12 ABI, also used by the ARM64 storage guest.
extern "C" {
struct crypt_device;
struct crypt_pbkdf_type {
    const char *type, *hash;
    unsigned time_ms, iterations, max_memory_kb, parallel_threads, flags;
};
int crypt_init(crypt_device**, const char*);
void crypt_free(crypt_device*);
int crypt_load(crypt_device*, const char*, void*);
const char* crypt_get_uuid(crypt_device*);
const char* crypt_get_cipher(crypt_device*);
const char* crypt_get_cipher_mode(crypt_device*);
int crypt_get_volume_key_size(crypt_device*);
int crypt_keyslot_status(crypt_device*, int);
int crypt_token_status(crypt_device*, int, const char**);
int crypt_token_json_get(crypt_device*, int, const char**);
int crypt_token_json_set(crypt_device*, int, const char*);
int crypt_set_pbkdf_type(crypt_device*, const crypt_pbkdf_type*);
int crypt_activate_by_passphrase(crypt_device*, const char*, int, const char*, size_t, unsigned);
int crypt_keyslot_add_by_passphrase(crypt_device*, int, const char*, size_t, const char*, size_t);
int crypt_keyslot_destroy(crypt_device*, int);
void crypt_token_external_disable(void);
}
int hwkm_request(uke_luks&, bool);
namespace {
struct Work {
    uke_luks req;
    char recovery[4097];
    char json[320];
};
static_assert(sizeof(uke_luks) == 172);
constexpr char prefix[] = R"({"type":"uke-hwkm-v1","keyslots":["1"],"wrapped":")";
constexpr char hex[] = "0123456789abcdef";
constexpr int recovery_slot = 0, hw_slot = 1, token = 0;
constexpr int inactive = 1, active_last = 3;

bool parse(Work& w, const char* json) {
    if (!json) return false;
    std::string_view s(json);
    if (!s.starts_with(prefix) || !s.ends_with("\"}") ||
        s.size() != sizeof(prefix)-1 + 2*sizeof(w.req.wrapped) + 2) return false;
    s.remove_prefix(sizeof(prefix)-1);
    for (auto& byte : w.req.wrapped) {
        const char *a = std::strchr(hex, s[0]), *b = std::strchr(hex, s[1]);
        if (!a || !b) return false;
        byte = static_cast<unsigned char>(((a-hex) << 4) | (b-hex));
        s.remove_prefix(2);
    }
    return true;
}

void encode(Work& w) {
    static_assert(sizeof(prefix)+2*sizeof(w.req.wrapped)+2 <= sizeof(w.json));
    char* out = stpcpy(w.json, prefix);
    for (auto b : w.req.wrapped) {
        *out++ = hex[b >> 4];
        *out++ = hex[b & 15];
    }
    std::memcpy(out, "\"}", 3);
}

bool unlock(crypt_device* cd, Work& w, const char* mapping) {
    const char* json = nullptr;
    if (crypt_token_json_get(cd, token, &json) != token || !parse(w, json) ||
        hwkm_request(w.req, false) != 0) return false;
    return crypt_activate_by_passphrase(cd, mapping, hw_slot,
        reinterpret_cast<const char*>(w.req.slot_key), sizeof(w.req.slot_key), 0) == hw_slot;
}

bool enroll(crypt_device* cd, Work& w, size_t minimum) {
    // Offline, single-writer enrollment only. Authenticate the existing recovery
    // slot before creating anything. Never format or replace an existing slot.
    if (isatty(STDIN_FILENO) || crypt_keyslot_status(cd, recovery_slot) != active_last ||
        crypt_keyslot_status(cd, hw_slot) != inactive || crypt_token_status(cd, token, nullptr) != inactive)
        return false;
    size_t length = 0;
    while (length < sizeof(w.recovery)) {
        ssize_t n = read(STDIN_FILENO, w.recovery+length, sizeof(w.recovery)-length);
        if (n == -1 && errno == EINTR) continue;
        if (n < 0) return false;
        if (!n) break;
        length += n;
    }
    if (length < minimum || length == sizeof(w.recovery) ||
        crypt_activate_by_passphrase(cd, nullptr, recovery_slot, w.recovery, length, 0) != recovery_slot ||
        hwkm_request(w.req, true) != 0) return false;
    encode(w);
    // CRYPT_PBKDF_NO_BENCHMARK, fixed resource use even in early boot.
    const crypt_pbkdf_type kdf{"argon2id", nullptr, 0, 4, 65536, 1, 2};
    if (crypt_set_pbkdf_type(cd, &kdf) != 0 ||
        crypt_keyslot_add_by_passphrase(cd, hw_slot, w.recovery, length,
            reinterpret_cast<const char*>(w.req.slot_key), sizeof(w.req.slot_key)) != hw_slot)
        return false;
    bool stored = crypt_token_json_set(cd, token, w.json) == token;
    explicit_bzero(w.req.slot_key, sizeof(w.req.slot_key));
    explicit_bzero(w.req.wrapped, sizeof(w.req.wrapped));
    if (stored && unlock(cd, w, nullptr)) return true;
    // Roll back only our new slot after rechecking independent recovery.
    if (crypt_activate_by_passphrase(cd, nullptr, recovery_slot, w.recovery, length, 0) == recovery_slot) {
        if ((stored && crypt_token_json_set(cd, token, nullptr) != token) ||
            crypt_keyslot_destroy(cd, hw_slot) != 0)
            std::fputs("UKE_HWKM_ROLLBACK_INCOMPLETE\n", stderr);
    }
    return false;
}
#ifdef UKE_HWKM_OFFLINE
// Exercise generate, prepare and repeatable derivation before shrinking ext4.
bool probe(Work& w, std::string_view uuid) {
    if (uuid.size() != sizeof(w.req.uuid)) return false;
    std::memcpy(w.req.uuid, uuid.data(), uuid.size());
    if (hwkm_request(w.req, true)) return false;
    std::memcpy(w.recovery, w.req.slot_key, sizeof(w.req.slot_key));
    explicit_bzero(w.req.slot_key, sizeof(w.req.slot_key));
    return !hwkm_request(w.req, false) &&
        !std::memcmp(w.recovery, w.req.slot_key, sizeof(w.req.slot_key));
}
#endif
bool run(crypt_device* cd, Work& w, std::string_view cmd, std::string_view uuid,
         const char* mapping) {
    if (crypt_load(cd, "LUKS2", nullptr) != 0 || !crypt_get_uuid(cd) ||
        uuid.size() != sizeof(w.req.uuid) || uuid != crypt_get_uuid(cd) ||
        !crypt_get_cipher(cd) || strcmp(crypt_get_cipher(cd), "aes") ||
        !crypt_get_cipher_mode(cd) || strcmp(crypt_get_cipher_mode(cd), "xts-plain64") ||
        crypt_get_volume_key_size(cd) != 64) return false;
    std::memcpy(w.req.uuid, uuid.data(), uuid.size());
    if (cmd == "enroll") return enroll(cd, w, 32);
#ifdef UKE_HWKM_OFFLINE
    if (cmd == "enroll-passphrase") return enroll(cd, w, 12);
#endif
    return unlock(cd, w, cmd == "open" ? mapping : nullptr);
}
}
int main(int argc, char** argv) {
#ifdef UKE_HWKM_OFFLINE
    if (argc == 2 && getpid() == 1 && !geteuid()) {
        if (!strcmp(argv[1], "finish-reboot")) reboot(RB_AUTOBOOT);
        reboot(RB_POWER_OFF);
        for (;;) pause();
    }
#endif
    if (argc != 4 || geteuid()) return 2;
    std::string_view cmd(argv[1]);
    const char* mapping = "uke-root";
#ifdef UKE_HWKM_OFFLINE
    const bool trial = cmd.starts_with("trial-");
    if (trial) cmd.remove_prefix(6);
#endif
    bool valid = cmd == "enroll" || cmd == "check" || cmd == "open";
#ifdef UKE_HWKM_OFFLINE
    valid |= !trial && (cmd == "enroll-passphrase" || cmd == "probe");
#endif
    if (!valid) return 2;
    const rlimit limit{0,0};
    if (setrlimit(RLIMIT_CORE, &limit) || prctl(PR_SET_DUMPABLE, 0)) return 1;
    crypt_token_external_disable();
    const int fd = open(argv[2], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st{};
    if (fd < 3 || fstat(fd, &st) || !S_ISBLK(st.st_mode) || flock(fd, LOCK_EX | LOCK_NB)) return 1;
    auto *w = static_cast<Work*>(mmap(nullptr, sizeof(Work), PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS, -1, 0));
    if (w == MAP_FAILED || mlock(w, sizeof(*w)) || madvise(w, sizeof(*w), MADV_DONTDUMP) ||
        madvise(w, sizeof(*w), MADV_WIPEONFORK)) return 1;
    int source_fd = fd;
#ifdef UKE_HWKM_OFFLINE
    if (trial) {
        if (!trial_volume(fd, argv[2])) return 2;
        source_fd = trial_source();
        if (source_fd < 3) return 1;
        mapping = "uke-hwkm-trial";
    }
#endif
    w->req.disk_fd = source_fd;
    crypt_device* cd = nullptr;
    bool ok =
#ifdef UKE_HWKM_OFFLINE
        cmd == "probe" ? probe(*w, argv[3]) :
#endif
        crypt_init(&cd, argv[2]) == 0 && run(cd, *w, cmd, argv[3], mapping);
    if (cd) crypt_free(cd);
    explicit_bzero(w, sizeof(*w));
    munmap(w, sizeof(*w));
    if (source_fd != fd) close(source_fd);
    close(fd);
    if (!ok) std::fputs("UKE_HWKM_LUKS_REFUSED\n", stderr);
    return ok ? 0 : 1;
}
