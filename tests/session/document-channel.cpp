// SPDX-License-Identifier: MIT
#include "../../boot/session/document-channel.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/wait.h>

namespace fs = std::filesystem;
using uke::session::DocumentChannel;
const std::string leaf = "İstanbul 你好.txt";

static void pairOf(int (&s)[2]) {
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s) == 0);
    int limit = 2048;
    assert(setsockopt(s[0], SOL_SOCKET, SO_SNDBUF, &limit, sizeof limit) == 0);
}

static void peer(int directory, bool write) {
    int s[2];
    pairOf(s);
    DocumentChannel broker(s[0], directory, {leaf, "large"}, write ? 2 : 0, 220000);
    close(s[0]);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        assert(dup2(s[1], 0) == 0 && dup2(s[1], 1) == 1);
        execlp("java", "java", "-cp", "classes", "org.senemos.storage.DocumentPeer",
               write ? "create" : "read", nullptr);
        _exit(127);
    }
    close(s[1]);
    for (;;) {
        auto p = broker.watch();
        if (p.fd < 0) break;
        assert(poll(&p, 1, 5000) == 1);
        broker.advance(p.revents);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

enum class End { host, owner, malformed };

static void withdraw(int directory, End reason) {
    int s[2];
    pairOf(s);
    DocumentChannel broker(s[0], directory, {}, 1, 42);
    close(s[0]);
    unsigned char buffer[32];
    broker.advance(POLLOUT);
    assert(recv(s[1], buffer, 20, MSG_WAITALL) == 20);
    if (reason == End::malformed) {
        const unsigned char oversized[]{0, 2, 0, 0};
        assert(send(s[1], oversized, 4, 0) == 4);
        try { broker.advance(POLLIN); assert(false); }
        catch (const std::system_error& e) { assert(e.code().value() == EPROTO); }
    } else {
        const unsigned char create[]{0, 0, 0, 2, 2, 'x'};
        for (const auto c : create) {
            assert(send(s[1], &c, 1, 0) == 1);
            broker.advance(POLLIN);
        }
        broker.advance(POLLOUT);
        assert(recv(s[1], buffer, 8, MSG_WAITALL) == 8 && buffer[7] == 0);
        if (reason == End::owner) {
            // The system owner keeps a duplicate of the provider endpoint.
            // Withdrawal must work even while the provider holds its FD.
            int guard = fcntl(s[1], F_DUPFD_CLOEXEC, 3);
            assert(guard >= 0 && shutdown(guard, SHUT_RDWR) == 0);
            close(guard);
            auto p = broker.watch();
            assert(poll(&p, 1, 1000) == 1);
            broker.advance(p.revents);
        } else {
            broker.revoke();
        }
    }
    assert(broker.watch().fd < 0 && recv(s[1], buffer, 1, 0) == 0);
    close(s[1]);
}

int main() {
    assert(fs::create_directory("media"));
    std::ofstream file("media/" + leaf, std::ios::binary);
    for (int i = 0; i < 150000; i++) file.put(static_cast<char>(i));
    file.close();
    std::ofstream("media/large").seekp(5LL << 30).put('S');
    std::ofstream("media/unselected") << "private";
    int directory = open("media", O_CLOEXEC | O_DIRECTORY | O_RDONLY);
    assert(directory >= 0);
    peer(directory, false);
    peer(directory, true);
    withdraw(directory, End::host);
    withdraw(directory, End::owner);
    withdraw(directory, End::malformed);
    close(directory);
    assert(!fs::exists("other"));
    assert(std::distance(fs::directory_iterator("media"), fs::directory_iterator{}) == 5);
    assert(fs::file_size("media/last") == 1);
    std::ifstream copy("media/kopya.bin", std::ios::binary);
    for (int i = 0; i < 150000; i++) assert(copy.get() == (i & 255));
    assert(copy.get() == EOF);
    std::cout << "PASS selected reads, 64-bit offsets, save-copy, quota, lock, cancellation and disconnect\n";
}
