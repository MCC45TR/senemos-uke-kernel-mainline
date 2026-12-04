// SPDX-License-Identifier: MIT
#include "axion-boot-module-set.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/utsname.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr char firmware_path_parameter[] = "/sys/module/firmware_class/parameters/path";
constexpr std::string_view native_firmware_path = "/vendor/firmware/uke-native\n";
constexpr char native_modules_directory[] = "/vendor_dlkm/lib/modules";
constexpr char native_modules_load[] = "/vendor_dlkm/lib/modules/modules.load";
constexpr std::size_t max_native_modules = 64;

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

int load_native_hardware_modules()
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
    std::ifstream load(native_modules_load);
    if (!append_native_module_names(load, command)) {
        std::fputs("Senemos native modules: invalid modules.load\n", stderr);
        return 1;
    }
    load.close();

    std::vector<char*> arguments;
    arguments.reserve(command.size() + 1);
    for (auto& argument : command)
        arguments.push_back(argument.data());
    arguments.push_back(nullptr);
    execv(arguments.front(), arguments.data());
    std::perror("Senemos native modules: modprobe");
    return 1;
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
    if (argc != 1 && !native)
        return 2;
    utsname kernel{};
    if (uname(&kernel) != 0 || kernel.release != expected_release) {
        std::fputs("Senemos boot modules: unexpected kernel release\n", stderr);
        return 1;
    }
    if (native)
        return load_native_hardware_modules();
    std::ifstream modules("/proc/modules");
    if (!boot_modules_are_live(modules))
        return 1;
    modules.close();
    execl("/vendor/bin/setprop", "setprop", "vendor.senemos.boot_modules.ready", "1", nullptr);
    std::perror("Senemos boot modules: setprop");
    return 1;
}
