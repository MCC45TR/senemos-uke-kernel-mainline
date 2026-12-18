// SPDX-License-Identifier: MIT
// Offline. No device mapper access or privilege is required.
#include "../../boot/session/rom-source.hpp"
#include <fstream>
#include <iostream>

using namespace uke::session;

int main(int argc, char** argv) {
    if (argc != 5 || !getuid()) return 2;
    frames::Fd dir(open(argv[2], O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    std::ifstream input(argv[3]);
    if (dir.value < 0 || !input) return 2;
    const std::string id(argv[1]), pin(argv[4]), record(std::istreambuf_iterator<char>(input), {});
    rom::Source source(dir.value, id, pin, record);
    if (source.id() != id || source.firstStage().empty()) return 1;
    auto reject = [](auto operation) {
        try { operation(); }
        catch (const std::invalid_argument&) { return; }
        throw std::logic_error("unexpected Android release accepted");
    };
    reject([&] { rom::Source other(dir.value, id + "x", pin, record); });
    auto changed = record;
    changed[changed.size() - 2] = changed[changed.size() - 2] == '1' ? '0' : '1';
    reject([&] { rom::Source other(dir.value, id, pin, changed); });
    reject([&] { rom::Source other(dir.value, id, pin.substr(1), record); });
    reject([&] { rom::Layout other(record + "\n", id); });
    reject([&] { rom::Layout other(record.substr(0, record.size() - 1), id); });
    auto replace = [&](std::string_view from, std::string_view to) {
        auto copy = record;
        copy.replace(copy.find(from), from.size(), to);
        reject([&] { rom::Layout other(copy, id); });
    };
    replace(" android17 ", " android16 ");
    replace("\nsystem_ext ", "\nsystem ");
    replace("\nproduct ", "\n../data ");
    replace("\nvend", "\nVend");
    replace("system ", "system 0");
    replace("odm ", "odm 18446744073709551616");
    replace("product ", "product 4096 ");
    auto layout = rom::Layout(record, id);
    replace(layout.at(4).digest, layout.at(0).digest);
    replace(layout.at(3).salt, std::string(64, 'G'));
    replace(std::to_string(layout.at(0).blocks * 4096), "8192");
    std::cout << "PASS pinned release, first init, all image sizes and 15 refused selections\n";
}
