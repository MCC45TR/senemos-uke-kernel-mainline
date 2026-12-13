// SPDX-License-Identifier: MIT
#include "axion-boot-module-set.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
constexpr char firmware_path_parameter[] = "/sys/module/firmware_class/parameters/path";
constexpr std::string_view native_firmware_path = "/vendor/firmware/uke-native\n";
constexpr char native_modules_directory[] = "/vendor_dlkm/lib/modules";
constexpr char native_modules_load[] = "/vendor_dlkm/lib/modules/modules.load";
constexpr std::size_t max_native_modules = 64;
constexpr char turnip_source[] = "/vendor_dlkm/lib64/vulkan.freedreno.so";
constexpr char turnip_vendor_path[] = "/vendor/lib64/hw/vulkan.freedreno.so";
constexpr std::string_view firmware_root = "/vendor/firmware/uke-native/";
constexpr std::string_view wireless_source_root = "/vendor_dlkm/firmware/";
constexpr char wpss_sysfs_root[] = "/sys/devices/platform/soc/9bb00000.remoteproc-wpss/remoteproc";
constexpr std::array wireless_files{
    "ath11k/WCN6750/hw1.0/board.bin", "ath11k/WCN6750/hw1.0/regdb.bin",
    "qca6750/wpss.mdt", "qca6750/wpss.b00", "qca6750/wpss.b01", "qca6750/wpss.b02",
    "qca6750/wpss.b03", "qca6750/wpss.b04", "qca6750/wpss.b05", "qca6750/wpss.b06",
    "qca6750/wpss.b07", "qca6750/wpss.b08", "qca6750/wpss.b09", "qca6750/wpss.b10",
    "qca6750/wpss.b12", "regulatory.db", "regulatory.db.p7s",
};

bool read_only_regular_file(int fd, struct stat& file)
{
    struct statvfs filesystem{};
    return fd >= 0 && fstat(fd, &file) == 0 && S_ISREG(file.st_mode) && file.st_size > 0 &&
           fstatvfs(fd, &filesystem) == 0 && (filesystem.f_flag & ST_RDONLY) != 0;
}

bool read_only_bind_matches(const char* source_path, const char* vendor_path)
{
    constexpr int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    const int source = open(source_path, flags);
    const int vendor = open(vendor_path, flags);
    struct stat source_file{}, vendor_file{};
    const bool active = read_only_regular_file(source, source_file) &&
                        read_only_regular_file(vendor, vendor_file) &&
                        source_file.st_dev == vendor_file.st_dev && source_file.st_ino == vendor_file.st_ino;
    if (source >= 0)
        close(source);
    if (vendor >= 0)
        close(vendor);
    return active;
}

bool wireless_firmware_is_visible()
{
    for (const auto* name : wireless_files) {
        const std::string source = std::string(wireless_source_root) + name;
        const std::string destination = std::string(firmware_root) + name;
        if (!read_only_bind_matches(source.c_str(), destination.c_str())) {
            std::fprintf(stderr, "Senemos wireless modules: firmware bind is missing for %s\n", name);
            return false;
        }
    }
    return true;
}

bool wpss_is_available(const char* sysfs_root)
{
    DIR* directory = opendir(sysfs_root);
    if (!directory)
        return false;
    bool found = false;
    bool available = false;
    while (const auto* entry = readdir(directory)) {
        const std::string_view name(entry->d_name);
        if (!name.starts_with("remoteproc") || name.size() == 10 ||
            name.substr(10).find_first_not_of("0123456789") != std::string_view::npos)
            continue;
        const std::string path = std::string(sysfs_root) + "/" + entry->d_name;
        std::string remote, firmware, state;
        std::ifstream name_file(path + "/name");
        if (!std::getline(name_file, remote) || remote != "wpss")
            continue;
        if (found) {
            available = false;
            break;
        }
        found = true;
        std::ifstream firmware_file(path + "/firmware");
        std::ifstream state_file(path + "/state");
        available = std::getline(firmware_file, firmware) && firmware == "qca6750/wpss.mdt" &&
                    std::getline(state_file, state) && (state == "offline" || state == "running");
    }
    closedir(directory);
    return available;
}

int report_turnip_bind(bool active)
{
    if (!active)
        std::fputs("Senemos Turnip: read-only driver bind is unavailable\n", stderr);
    execl("/vendor/bin/setprop", "setprop", "vendor.senemos.turnip.ready", active ? "1" : "0", nullptr);
    std::perror("Senemos Turnip: setprop");
    return 1;
}

bool native_firmware_path_is_active(std::istream& parameter)
{
    std::array<char, native_firmware_path.size() + 1> value{};
    parameter.read(value.data(), value.size());
    return parameter.eof() && !parameter.bad() &&
           std::string_view(value.data(), parameter.gcount()) == native_firmware_path;
}

bool append_native_module_names(std::istream& load, std::vector<std::string>& command)
{
    const auto first_module = command.size();
    std::array<char, 8193> data{};
    load.read(data.data(), data.size());
    if (!load.eof() || load.bad())
        return false;
    std::istringstream names(std::string(data.data(), load.gcount()));
    for (std::string module; std::getline(names, module);) {
        if (!module.ends_with(".ko") || module.size() <= 3 || module.size() > 58 ||
            command.size() - first_module >= max_native_modules)
            return false;
        module.resize(module.size() - 3);
        if (module.front() == '-' || module.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
            return false;
        for (char& character : module) {
            if (character == '-')
                character = '_';
        }
        for (std::size_t previous = first_module; previous < command.size(); ++previous) {
            if (module == command[previous])
                return false;
        }
        command.push_back(module);
    }
    return !names.bad() && command.size() > first_module;
}

int exec_modprobe(std::vector<std::string>& command)
{
    std::vector<char*> arguments;
    arguments.reserve(command.size() + 1);
    for (auto& argument : command)
        arguments.push_back(argument.data());
    arguments.push_back(nullptr);
    execv(arguments.front(), arguments.data());
    std::perror("Senemos native modules: modprobe");
    return 1;
}

bool load_wireless_transport(std::vector<std::string>& command)
{
    const pid_t child = fork();
    if (child < 0) {
        std::perror("Senemos wireless modules: fork");
        return false;
    }
    if (child == 0)
        _exit(exec_modprobe(command));
    int status = 0;
    pid_t finished;
    do {
        finished = waitpid(child, &status, 0);
    } while (finished < 0 && errno == EINTR);
    return finished == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int load_native_hardware_modules(bool wireless)
{
    std::ifstream parameter(firmware_path_parameter);
    if (!native_firmware_path_is_active(parameter)) {
        std::fputs("Senemos native modules: firmware search path is not active\n", stderr);
        return 1;
    }
    parameter.close();

    std::vector<std::string> command{
        "/vendor/bin/modprobe", "-b", "-s", "-d", native_modules_directory, "-a",
    };
    const auto first_module = command.size();
    std::ifstream load(native_modules_load);
    if (!append_native_module_names(load, command)) {
        std::fputs("Senemos native modules: invalid modules.load\n", stderr);
        return 1;
    }
    load.close();

    const auto has_module = [&](std::string_view name) {
        return std::find(command.begin() + first_module, command.end(), name) != command.end();
    };
    if (!wireless) {
        if (has_module("ath11k_ahb")) {
            std::fputs("Senemos native modules: WCN6750 requires the wireless loader\n", stderr);
            return 1;
        }
        return exec_modprobe(command);
    }
    if (command.back() != "ath11k_ahb" || !has_module("qcom_q6v5_pas") ||
        !has_module("qrtr_smd") || has_module("ath11k_pci")) {
        std::fputs("Senemos wireless modules: invalid WCN6750 module order\n", stderr);
        return 1;
    }
    if (!wireless_firmware_is_visible())
        return 1;
    command.pop_back();
    if (!load_wireless_transport(command)) {
        std::fputs("Senemos wireless modules: transport module loading failed\n", stderr);
        return 1;
    }
    // The ath11k driver starts WPSS after its remote processor has registered.
    using namespace std::chrono_literals;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!wpss_is_available(wpss_sysfs_root)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::fputs("Senemos wireless modules: the fitted WPSS remote processor is unavailable\n", stderr);
            return 1;
        }
        std::this_thread::sleep_for(100ms);
    }
    if (!wireless_firmware_is_visible())
        return 1;
    command.resize(first_module);
    command.emplace_back("ath11k_ahb");
    return exec_modprobe(command);
}

bool boot_modules_are_live(std::istream& modules)
{
    std::array<bool, expected_modules.size()> live{};
    for (std::string line; std::getline(modules, line);) {
        std::istringstream fields(line);
        std::string name, size, references, dependents, state;
        if (!(fields >> name >> size >> references >> dependents >> state)) {
            std::fputs("Senemos boot modules: invalid /proc/modules entry\n", stderr);
            return false;
        }
        for (std::size_t index = 0; index < expected_modules.size(); ++index) {
            if (name != expected_modules[index])
                continue;
            if (state != "Live" || live[index]) {
                std::fprintf(stderr, "Senemos boot modules: %s is not uniquely live\n", name.c_str());
                return false;
            }
            live[index] = true;
        }
    }
    if (modules.bad() || !modules.eof()) {
        std::fputs("Senemos boot modules: failed to read /proc/modules\n", stderr);
        return false;
    }
    for (std::size_t index = 0; index < expected_modules.size(); ++index) {
        if (!live[index]) {
            std::fprintf(stderr, "Senemos boot modules: missing %s\n", expected_modules[index].data());
            return false;
        }
    }
    return true;
}
}

int main(int argc, char** argv)
{
    const bool native = argc == 2 && std::string_view(argv[1]) == "--load-native-hardware";
    const bool wireless = argc == 2 && std::string_view(argv[1]) == "--load-native-wireless";
    const bool turnip = argc == 2 && std::string_view(argv[1]) == "--check-turnip-bind";
    if (argc != 1 && !native && !wireless && !turnip)
        return 2;
    utsname kernel{};
    const bool expected_kernel = uname(&kernel) == 0 && kernel.release == expected_release;
    if (turnip)
        return report_turnip_bind(expected_kernel && read_only_bind_matches(turnip_source, turnip_vendor_path));
    if (!expected_kernel) {
        std::fputs("Senemos boot modules: unexpected kernel release\n", stderr);
        return 1;
    }
    if (native || wireless)
        return load_native_hardware_modules(wireless);
    std::ifstream modules("/proc/modules");
    if (!boot_modules_are_live(modules))
        return 1;
    modules.close();
    execl("/vendor/bin/setprop", "setprop", "vendor.senemos.boot_modules.ready", "1", nullptr);
    std::perror("Senemos boot modules: setprop");
    return 1;
}
