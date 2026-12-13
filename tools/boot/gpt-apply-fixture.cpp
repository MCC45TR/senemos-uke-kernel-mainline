// SPDX-License-Identifier: MIT
// Exercise the Senemos GPT commit implementation on an owned regular file.
#include "../../boot/image/provision/gpt-packet.hpp"

#include <fcntl.h>
#include <iostream>
#include <sys/file.h>
#include <sys/stat.h>

namespace {
using namespace uke::provision;

struct File {
    explicit File(const char *path, int mode)
        : fd(open(path, mode | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) {
        if (fd < 0) throw std::runtime_error("Cannot open the GPT fixture file");
    }
    ~File() { close(fd); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    int fd;
};

} // namespace

int main(int argc, char **argv) {
    try {
        require(argc == 5 || argc == 6, "Usage: gpt-apply-fixture IMAGE PACKET SHA256 CONFIRMATION [RESUME|STOP_AFTER]");
        const File input(argv[2], O_RDONLY);
        struct stat packet_info{};
        require(fstat(input.fd, &packet_info) == 0 && S_ISREG(packet_info.st_mode) &&
                packet_info.st_size > 0 && static_cast<std::uint64_t>(packet_info.st_size) <= max_packet_size,
                "Unexpected GPT transaction length");
        const auto bytes = read_at(input.fd, 0, static_cast<std::size_t>(packet_info.st_size));
        const auto packet = parse_packet(bytes, argv[3], argv[4]);
        require(packet.unit == "-", "A fitted UFS transaction cannot be applied by the fixture tool");
        const bool resume = argc == 6 && std::string_view(argv[5]) == "RESUME";
        const auto stop = argc == 6 && !resume ? number(argv[5]) : 0;
        require(stop <= 4, "Invalid interruption fixture position");
        struct stat name_info{};
        require(lstat(argv[1], &name_info) == 0 && S_ISREG(name_info.st_mode), "An owned regular fixture image is required");
        const File image(argv[1], O_RDWR);
        struct stat image_info{};
        require(fstat(image.fd, &image_info) == 0 && S_ISREG(image_info.st_mode) &&
                image_info.st_uid == geteuid() && image_info.st_nlink == 1 &&
                image_info.st_dev == name_info.st_dev && image_info.st_ino == name_info.st_ino &&
                static_cast<std::uint64_t>(image_info.st_size) == packet.disk.capacity &&
                flock(image.fd, LOCK_EX | LOCK_NB) == 0,
                "Cannot claim the reviewed regular fixture image");
        commit_gpt(image.fd, packet.stock, packet.before, packet.target, packet.disk,
                   packet.action, resume, static_cast<unsigned>(stop));
        std::cout << "GPT metadata written and both copies verified\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
