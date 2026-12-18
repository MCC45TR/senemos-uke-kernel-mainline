// SPDX-License-Identifier: MIT
#pragma once
#include "documents.hpp"
#include <algorithm>
#include <array>
#include <poll.h>
#include <sys/socket.h>
#include <vector>

namespace uke::session {

// One connected AF_UNIX stream per grant. Drive on the owner's thread,
// handling lock and withdrawal before socket readiness. No guest paths
// are used for reads. Indices refer to files opened at approval time.
class DocumentChannel final {
    using Bytes = std::vector<unsigned char>;
    static constexpr std::size_t chunk = 65536;
    Documents documents;
    std::vector<std::unique_ptr<Documents::Reader>> readers;
    std::unique_ptr<Documents::Creation> pending;
    std::uint64_t remaining;
    unsigned creations;
    int socket = -1;
    Bytes input, output;
    std::size_t received = 0, sent = 0;

    static void require(bool valid, int error = EPROTO) {
        if (!valid) throw std::system_error(error, std::generic_category(), "document channel");
    }
    static void put(Bytes& data, std::uint64_t value, unsigned width = 4) {
        while (width) data.push_back(static_cast<unsigned char>(value >> (8 * --width)));
    }
    std::uint64_t get(std::size_t start, unsigned width = 4) const {
        require(start + width <= input.size());
        std::uint64_t value = 0;
        while (width--) value = (value << 8) | input[start++];
        return value;
    }
    void respond(const Bytes& data, int error = 0) {
        output.clear();
        sent = 0;
        put(output, data.size() + 4);
        put(output, static_cast<unsigned>(error));
        output.insert(output.end(), data.begin(), data.end());
        input.resize(4);
        received = 0;
    }

    void process() {
        Bytes data;
        switch (input[4]) {
        case 1: { // Read by selection index.
            require(input.size() == 21);
            const auto index = get(5), offset = get(9, 8), length = get(17);
            require(index < readers.size() && offset <= INT64_MAX && length <= chunk, EINVAL);
            data.resize(length);
            data.resize(readers[index]->read(static_cast<off_t>(offset), data));
            break;
        }
        case 2: { // Begin an exclusive creation.
            require(!pending && creations, EACCES);
            require(input.size() > 5 && input.size() <= 260, EINVAL);
            const std::string leaf(input.begin() + 5, input.end());
            pending.reset(new Documents::Creation(documents.create(leaf)));
            break;
        }
        case 3: { // Append only. Charge abandoned writes as well.
            require(bool(pending), EACCES);
            const auto bytes = std::span(input).subspan(5);
            require(bytes.size() <= remaining, EDQUOT);
            remaining -= bytes.size();
            pending->append(bytes);
            break;
        }
        case 4:
            require(input.size() == 5 && pending, EACCES);
            --creations;
            try { pending->publish(); }
            catch (const std::system_error& error) {
                // A conflict did not publish. A failed directory sync may have.
                if (error.code().value() == EEXIST) ++creations;
                throw;
            }
            pending.reset();
            break;
        case 5:
            require(input.size() == 5);
            pending.reset();
            break;
        default:
            require(false);
        }
        respond(data);
    }

public:
    // Duplicate the connected endpoint. The owner closes its original.
    DocumentChannel(int endpoint, int directory, const std::vector<std::string>& selected,
                    unsigned maxFiles = 0, std::uint64_t maxBytes = 0)
        : documents(directory, maxFiles ? Documents::Access::create : Documents::Access::read),
          remaining(maxBytes), creations(maxFiles) {
        int type = 0;
        socklen_t length = sizeof(type);
        sockaddr_storage peer{};
        socklen_t size = sizeof(peer);
        require(getsockopt(endpoint, SOL_SOCKET, SO_TYPE, &type, &length) == 0 &&
                type == SOCK_STREAM && getpeername(endpoint, reinterpret_cast<sockaddr*>(&peer), &size) == 0 &&
                peer.ss_family == AF_UNIX, EINVAL);
        require(selected.size() <= 128 && (!selected.empty() || maxFiles), EINVAL);
        Bytes catalog;
        put(catalog, 0x554b4401);
        put(catalog, maxFiles);
        put(catalog, selected.size());
        std::set<std::string> seen;
        for (const auto& name : selected) {
            require(seen.insert(name).second, EINVAL);
            std::unique_ptr<Documents::Reader> file(new Documents::Reader(documents.openDocument(name)));
            put(catalog, name.size());
            catalog.insert(catalog.end(), name.begin(), name.end());
            put(catalog, static_cast<std::uint64_t>(file->size()), 8);
            readers.push_back(std::move(file));
        }
        respond(catalog);
        socket = fcntl(endpoint, F_DUPFD_CLOEXEC, 3);
        require(socket >= 0, errno);
    }
    ~DocumentChannel() { revoke(); }
    void revoke() {
        documents.revoke();
        pending.reset();
        readers.clear();
        if (socket >= 0) {
            shutdown(socket, SHUT_RDWR);
            close(socket);
            socket = -1;
        }
    }
    pollfd watch() const { return {socket, static_cast<short>(sent < output.size() ? POLLOUT : POLLIN), 0}; }
    // At most one nonblocking I/O and one bounded request per turn.
    void advance(short events) try {
        if (socket < 0) return;
        if (events & (POLLHUP | POLLERR | POLLNVAL)) return revoke();
        const bool writing = sent < output.size();
        if (!(events & watch().events)) return;
        const auto n = writing
            ? send(socket, output.data() + sent, output.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT)
            : recv(socket, input.data() + received, input.size() - received, MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) return revoke();
        if (writing) {
            sent += static_cast<std::size_t>(n);
            return;
        }
        received += static_cast<std::size_t>(n);
        if (received != input.size()) return;
        if (received == 4) {
            const auto size = get(0);
            require(size && size <= chunk + 1);
            input.resize(4 + size);
            return;
        }
        try { process(); }
        catch (const std::system_error& error) {
            pending.reset();
            if (error.code().value() == EPROTO) return revoke();
            respond({}, error.code().value());
        }
    } catch (...) {
        revoke();
        throw;
    }
};
} // namespace uke::session
