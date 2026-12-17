// SPDX-License-Identifier: MIT
// Dedicated offline Fedora transfer. No TCP listener or plaintext fallback.
#pragma once
#include <array>
#include <csignal>
#include <fcntl.h>
#include <linux/magic.h>
#include <memory>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <termios.h>
#include <unistd.h>

namespace uke::transfer {
inline void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Both peers use a private, one-installation directory containing their
// own identity and the exact expected certificate of the other endpoint.
class Channel {
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context{SSL_CTX_new(TLS_method()), SSL_CTX_free};
    std::unique_ptr<SSL, decltype(&SSL_free)> session{nullptr, SSL_free};

    static std::string file(const std::string& base, const char* name) {
        const auto path = base + "/" + name;
        struct stat st{};
        check(lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
              st.st_nlink == 1 && (st.st_mode & 0077) == 0 && st.st_size > 0 && st.st_size <= 16384,
              "Invalid private pairing file");
        return path;
    }

public:
    Channel(const std::string& base, bool server) {
        struct stat st{};
        struct statfs volume{};
        const rlimit disabled{};
        check(setrlimit(RLIMIT_CORE, &disabled) == 0, "Cannot disable core files");
        check(lstat(base.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid() &&
              (st.st_mode & 07777) == 0700, "Invalid pairing directory");
        check(statfs(base.c_str(), &volume) == 0 &&
              (volume.f_type == TMPFS_MAGIC || (server && volume.f_type == RAMFS_MAGIC)),
              "Pairing directory must be in RAM");
        const auto cert = file(base, "local.pem");
        const auto key = file(base, "local.key");
        const auto peer = file(base, "peer.pem");
        std::unique_ptr<BIO, decltype(&BIO_free)> input(BIO_new_file(peer.c_str(), "r"), BIO_free);
        check(input != nullptr, "Cannot read paired certificate");
        std::unique_ptr<X509, decltype(&X509_free)> pin(PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr), X509_free);
        auto* ctx = context.get();
        check(ctx && pin, "Cannot initialize paired context");
        SSL_CTX_set_default_passwd_cb(ctx, [](char*, int, int, void*) { return 0; });
        check(SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) == 1 &&
              SSL_CTX_set_num_tickets(ctx, 0) == 1 &&
              SSL_CTX_use_certificate_file(ctx, cert.c_str(), SSL_FILETYPE_PEM) == 1 &&
              SSL_CTX_use_PrivateKey_file(ctx, key.c_str(), SSL_FILETYPE_PEM) == 1 &&
              SSL_CTX_check_private_key(ctx) == 1 &&
              X509_cmp(SSL_CTX_get0_certificate(ctx), pin.get()) != 0 &&
              X509_STORE_add_cert(SSL_CTX_get_cert_store(ctx), pin.get()) == 1,
              "Cannot configure paired TLS");
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
        SSL_CTX_set_verify_depth(ctx, 0);
        SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
        session.reset(SSL_new(ctx));
        auto* ssl = session.get();
        check(ssl != nullptr, "Cannot create TLS session");
        // An already opened bidirectional USB serial line, never a path from the remote peer.
        termios settings{};
        check((fcntl(STDIN_FILENO, F_GETFL) & O_ACCMODE) == O_RDWR &&
              tcgetattr(STDIN_FILENO, &settings) == 0, "Bidirectional serial input required");
        cfmakeraw(&settings);
        check(tcsetattr(STDIN_FILENO, TCSANOW, &settings) == 0, "Cannot configure transfer terminal");
        std::signal(SIGPIPE, SIG_IGN);
        alarm(90);
        BIO* io = BIO_new_fd(STDIN_FILENO, BIO_NOCLOSE);
        check(io != nullptr, "Cannot open serial BIO");
        SSL_set_bio(ssl, io, io);
        check((server ? SSL_accept(ssl) : SSL_connect(ssl)) == 1 &&
              SSL_get_verify_result(ssl) == X509_V_OK && SSL_get0_peer_certificate(ssl) &&
              X509_cmp(SSL_get0_peer_certificate(ssl), pin.get()) == 0, "Paired TLS verification failed");
        alarm(10800);
    }

    void send(std::string_view data) {
        std::size_t n = 0;
        check(SSL_write_ex(session.get(), data.data(), data.size(), &n) == 1 && n == data.size(),
              "Serial transfer failed");
    }

    std::size_t read(void* data, std::size_t size) {
        std::size_t n = 0;
        ERR_clear_error();
        const auto rc = SSL_read_ex(session.get(), data, size, &n);
        if (rc == 1) return n;
        check(SSL_get_error(session.get(), rc) == SSL_ERROR_ZERO_RETURN, "Incomplete TLS stream");
        return 0;
    }

    std::string line() {
        std::string data;
        char c{};
        while (read(&c, 1)) {
            if (c == '\n') return data;
            check(c >= ' ' && c <= '~' && data.size() < 160, "Invalid transfer header");
            data += c;
        }
        throw std::runtime_error("Incomplete transfer header");
    }

    void finish() {
        alarm(60);
        const int rc = SSL_shutdown(session.get());
        check(rc == 1 || (rc == 0 && SSL_shutdown(session.get()) == 1), "TLS shutdown failed");
        alarm(0);
    }
};
} // namespace uke::transfer
