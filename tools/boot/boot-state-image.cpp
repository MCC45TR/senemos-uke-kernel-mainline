// SPDX-License-Identifier: MIT
// Emit a registered boot-state partition image on the PC.
#include "../../boot/image/boot-selector/state.hpp"

#include <iostream>
#ifdef _WIN32
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#endif

using namespace uke::boot_selector;

int main(int argc, char **argv) {
    try {
        if (argc != 7) throw std::invalid_argument(
            "Usage: boot-state-image STATE_UUID FEDORA_UUID USERDATA_UUID SUPER_UUID RESCUE_UUID_OR_DASH EPOCH_UUID");
        State state{};
        state.installation = parse_id(argv[1]);
        state.registration = {parse_id(argv[2]), parse_id(argv[3]), parse_id(argv[4]),
            std::string_view(argv[5]) == "-" ? InstallId{} : parse_id(argv[5])};
        state.epoch = parse_id(argv[6]);
        state.generation = 1;
        const auto record = encode(state);
#ifdef _WIN32
        if (_setmode(_fileno(stdout), _O_BINARY) == -1)
            throw std::runtime_error("Cannot set binary output");
#endif
        const Record empty{};
        for (std::size_t offset = 0; offset < partition_bytes; offset += record.size()) {
            const auto &block = offset == 0 || offset == second_record ? record : empty;
            std::cout.write(reinterpret_cast<const char *>(block.data()), static_cast<std::streamsize>(block.size()));
        }
        if (!std::cout.flush()) throw std::runtime_error("Cannot write the complete boot state image");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
