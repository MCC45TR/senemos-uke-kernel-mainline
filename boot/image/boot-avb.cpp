// SPDX-License-Identifier: MIT
// Host-only CLI. The shared core also validates metadata in the guarded updater.
#include "boot-avb-core.hpp"

int main(int argc, char** argv) {
    using namespace uke_boot_avb;
    try {
        if (argc == 4 && std::string(argv[1]) == "formats") {
            const auto m = metadata(argv[3]);
            formats(read(argv[2], capacity, capacity), m);
            return 0;
        }
        if ((argc != 5 && argc != 6) || std::string(argv[1]) != "seal" ||
            (argc == 6 && std::string(argv[5]) != "compat"))
            throw std::runtime_error("Usage: boot-avb seal INPUT NEW_OUTPUT METADATA [compat] | formats INPUT METADATA");
        const auto m = metadata(argv[4]);
        write_new(argv[3], seal(read(argv[2], capacity, capacity), m, argc == 6));
    } catch (const std::exception& e) {
        std::cerr << "boot-avb: " << e.what() << '\n'; return 1;
    }
}
