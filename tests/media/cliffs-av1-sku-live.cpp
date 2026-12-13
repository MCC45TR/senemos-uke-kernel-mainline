// SPDX-License-Identifier: GPL-2.0-only
// Report the documented Cliffs AV1 feature bit through one positioned NVMEM read.
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace {
constexpr char Tree[] = "/sys/firmware/devicetree/base";
constexpr char Provider[] = "/sys/bus/nvmem/devices/qfprom0";
constexpr char Board[] = "xiaomi,uke\0";
constexpr char Compatible[] = "qcom,cliffs-qfprom\0qcom,qfprom\0";
constexpr off_t FeatureRow = 0x118;
constexpr std::uintmax_t FuseWindow = 0x1000;

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string property(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    std::array<char, 256> value{};
    require(input.is_open(), "Could not open the device tree property");
    input.read(value.data(), value.size());
    require(input.eof() && !input.bad() && input.gcount() > 0, "Unexpected device tree property size");
    return {value.data(), static_cast<std::size_t>(input.gcount())};
}

struct Descriptor {
    int fd;
    explicit Descriptor(const std::filesystem::path &path)
        : fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW))
    {
        if (fd < 0)
            throw std::system_error(errno, std::generic_category(), "Open read-only NVMEM provider");
    }
    ~Descriptor() { close(fd); }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
};

unsigned av1Disabled(int fd)
{
    std::array<unsigned char, 4> value{};
    const ssize_t result = pread(fd, value.data(), value.size(), FeatureRow);
    if (result < 0)
        throw std::system_error(errno, std::generic_category(), "Read Cliffs feature row");
    require(result == static_cast<ssize_t>(value.size()), "Short Cliffs feature-row read");
    // IRIS_DISABLE_AV1 is bit 13 of the little-endian feature word.
    return (value[1] >> 5) & 1;
}
}

int main(int argc, char **)
{
    try {
        require(argc == 1 && geteuid() == 0, "Run as root with no arguments");
        utsname running{};
        require(uname(&running) == 0 && std::string_view(running.machine) == "aarch64" &&
                std::string_view(running.release) == "7.3.6-19-unstable",
                "Requires the Cliffs QFPROM qualification kernel");
        const std::filesystem::path tree = Tree;
        const std::filesystem::path provider = Provider;
        const auto node = tree / "soc/qfprom@221c8000";
        const auto board = property(tree / "compatible");
        require(board.starts_with(std::string_view(Board, sizeof(Board) - 1)), "Requires Xiaomi Uke");
        require(std::filesystem::canonical(provider / "of_node") == node,
                "Unexpected Cliffs NVMEM provider");
        require(property(node / "compatible") == std::string_view(Compatible, sizeof(Compatible) - 1),
                "Unexpected Cliffs QFPROM compatibility");
        require(property(node / "reg") == std::string_view("\x22\x1c\x80\x00\x00\x00\x10\x00", 8) &&
                property(node / "feat_conf6@0118/reg") == std::string_view("\x00\x00\x01\x18\x00\x00\x00\x04", 8),
                "Unexpected Cliffs feature-row layout");
        const Descriptor device(provider / "nvmem");
        struct stat info{};
        require(fstat(device.fd, &info) == 0 && S_ISREG(info.st_mode) &&
                static_cast<std::uintmax_t>(info.st_size) == FuseWindow && (info.st_mode & 0222) == 0,
                "Expected the read-only Cliffs QFPROM window");
        const auto disabled = av1Disabled(device.fd);
        std::cout << "iris_disable_av1=" << disabled << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "Cliffs AV1 SKU: " << error.what() << '\n';
        return 1;
    }
}
