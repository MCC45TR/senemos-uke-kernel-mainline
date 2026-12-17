// SPDX-License-Identifier: MIT
// Disposable PC transport for Android's fastboot TCP v1 protocol.
// Run only from the PC Fastboot tests in a private namespace.
#include <arpa/inet.h>
#include <endian.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using std::string;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool receive(int fd, void* data, size_t bytes) {
    auto size = recv(fd, data, bytes, MSG_WAITALL);
    if (!size) return false;
    require(size == static_cast<ssize_t>(bytes), "incomplete frame");
    return true;
}

void reply(int fd, const string& message) {
    const auto n = htobe64(message.size());
    require(send(fd, &n, sizeof n, MSG_NOSIGNAL) == sizeof n &&
            send(fd, message.data(), message.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(message.size()),
            "response failed");
}

void download(int fd, const string& hex, bool ram = false) {
    unsigned remaining = 0;
    const auto end = hex.data() + hex.size();
    const auto result = std::from_chars(hex.data(), end, remaining, 16);
    require(hex.size() == 8 && result.ec == std::errc{} && result.ptr == end &&
            remaining && remaining <= 0x10000000, "invalid download");
    reply(fd, "DATA" + hex);
    std::array<char, 65536> buffer;
    std::array<char, 65536> expected;
    std::ifstream image;
    if (ram) {
        image.open("/expected.img", std::ios::binary | std::ios::ate);
        require(image && image.tellg() == remaining, "RAM download length differs");
        image.seekg(0);
    }
    while (remaining) {
        uint64_t n;
        require(receive(fd, &n, sizeof n), "missing data");
        n = be64toh(n);
        require(n && n <= remaining, "invalid frame length");
        remaining -= n;
        while (n) {
            auto size = std::min<uint64_t>(n, buffer.size());
            require(receive(fd, buffer.data(), size), "truncated download");
            if (ram) {
                image.read(expected.data(), size);
                require(image && std::equal(buffer.begin(), buffer.begin() + size, expected.begin()),
                        "RAM payload differs");
            }
            n -= size;
        }
    }
}
}

int main(int argc, char** argv) try {
    require(argc == 2 || argc == 4, "expected slot and optional rejected variable");
    auto interfaces = if_nameindex();
    require(interfaces && interfaces[0].if_name && string(interfaces[0].if_name) == "lo" &&
            !interfaces[1].if_name && access("/dev/bus/usb", F_OK) != 0, "isolation missing");
    if_freenameindex(interfaces);
    const bool ram = string(argv[1]) == "--ram" || string(argv[1]) == "--ram-disconnect";
    const bool disconnect = string(argv[1]) == "--ram-disconnect";
    require(!ram || argc == 2, "unexpected RAM arguments");
    string slot = ram ? "a" : argv[1];
    require(slot == "a" || slot == "b", "unexpected slot");
    std::map<string,string> vars{
        {"product","uke"}, {"unlocked","yes"}, {"is-userspace","no"}, {"slot-count","2"},
        {"current-slot",slot}, {"snapshot-update-status","none"}, {"max-download-size","0x10000000"},
        {"serialno","fixture"}, {"version","0.4"}, {"version-bootloader","fixture"},
        {"version-baseband","fixture"}, {"super-partition-name","super"}
    };
    std::ifstream sizes("/sizes");
    unsigned long long bytes;
    string part;
    while (sizes >> part >> bytes) {
        char value[24];
        std::snprintf(value, sizeof value, "0x%016llX", bytes);
        vars["partition-size:" + part] = value;
        vars["has-slot:" + part] = "no";
        vars["is-logical:" + part] = "no";
        vars["partition-type:" + part] = "raw";
        if (part.ends_with("_a") || part.ends_with("_b"))
            vars["has-slot:" + part.substr(0, part.size()-2)] = "yes";
    }
    bool negative = argc == 4;
    if (negative) vars.at(argv[2]) = argv[3];
    int server = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof local;
    auto address = reinterpret_cast<sockaddr*>(&local);
    require(server >= 0 && bind(server, address, len) == 0 && listen(server, 1) == 0 &&
            getsockname(server, address, &len) == 0, "cannot open loopback");
    auto target = "tcp:127.0.0.1:" + std::to_string(ntohs(local.sin_port));
    auto child = fork();
    require(child >= 0, "cannot start fastboot");
    if (!child) {
        if (ram) {
            execl("/usr/bin/fastboot", "fastboot", "-s", target.c_str(), "boot", "/ram.img",
                  static_cast<char*>(nullptr));
            _exit(127);
        }
        execl("/usr/bin/fastboot", "fastboot", "-s", target.c_str(), "--skip-reboot",
              "--skip-secondary", "update", "/factory.zip", static_cast<char*>(nullptr));
        _exit(127);
    }
    int fd = accept(server, nullptr, nullptr);
    close(server);
    char version[4];
    require(fd >= 0 && receive(fd, version, 4) && string(version,4) == "FB01" &&
            send(fd, version, 4, MSG_NOSIGNAL) == 4, "TCP version mismatch");
    bool pending = false, selected = false, queried = false;
    bool boot_requested = false;
    std::vector<string> writes;
    uint64_t length;
    while (receive(fd, &length, sizeof length)) {
        length = be64toh(length);
        require(length && length <= 4096, "invalid command length");
        string cmd(length, '\0');
        require(receive(fd, cmd.data(), cmd.size()), "truncated command");
        if (cmd.starts_with("getvar:")) {
            auto key = cmd.substr(7);
            if (negative && key == argv[2]) queried = true;
            reply(fd, vars.contains(key) ? "OKAY" + vars.at(key) : "FAILunknown");
            continue;
        }
        require(!negative, "client attempted to modify rejected device");
        if (ram) {
            if (cmd.starts_with("download:") && !pending && !boot_requested) {
                download(fd, cmd.substr(9), true);
                pending = true;
            } else {
                require(cmd == "boot" && pending && !boot_requested, "unexpected RAM operation");
                boot_requested = true;
                pending = false;
                if (disconnect) break;
            }
        } else if (cmd == "set_active:" + slot && writes.empty() && !pending && !selected) {
            selected = true;
        } else if (cmd.starts_with("download:") && !pending) {
            download(fd, cmd.substr(9));
            pending = true;
        } else if (cmd.starts_with("flash:") && pending) {
            const auto name = cmd.substr(6);
            if (name != "super" || writes.empty() || writes.back() != "super") writes.push_back(name);
            pending = false;
        } else {
            throw std::runtime_error("unexpected fastboot operation: " + cmd);
        }
        reply(fd, "OKAY");
    }
    close(fd);
    int status = 0;
    require(waitpid(child, &status, 0) == child && WIFEXITED(status), "fastboot terminated");
    if (ram) {
        require(boot_requested && !pending && !selected && writes.empty(), "RAM boot request missing");
        require((WEXITSTATUS(status) != 0) == disconnect, "unexpected RAM client result");
        std::printf("PASS exact RAM transfer, one boot request, no writes, %s\n",
                    disconnect ? "lost response" : "acknowledged");
        return 0;
    }
    if (negative) {
        require(queried && WEXITSTATUS(status) == 1, "variable check did not reject device");
        return 0;
    }
    std::vector<string> expected{"super"};
    for (string name : {"vendor_boot", "init_boot", "dtbo", "boot", "vbmeta_system", "vbmeta"})
        expected.push_back(name + "_" + slot);
    require(WEXITSTATUS(status) == 0 && !pending && writes == expected, "unexpected partition list");
    std::printf("PASS isolated fastboot ZIP64, seven targets, slot %s, reselected %s\n",
                slot.c_str(), selected ? "yes" : "no");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
