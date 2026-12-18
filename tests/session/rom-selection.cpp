// SPDX-License-Identifier: MIT
// Offline. No device mapper access or privilege is required.
#include "../../boot/session/rom-apex.hpp"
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

    using namespace rom::apex;
    std::array<unsigned char, 46> zip{0x50, 0x4b, 3, 4, 10, 0, 0, 8};
    zip[19] = zip[23] = zip[26] = 16;
    zip[28] = 0xd2;
    zip[29] = 0x0f;
    memcpy(zip.data() + 30, "apex_payload.img", 16);
    if (payloadSize(zip, 12288) != 4096) return 1;
    for (auto index : {0, 4, 6, 8, 18, 22, 26, 28, 30}) {
        auto copy = zip;
        copy[index] ^= 1;
        reject([&] { payloadSize(copy, 12288); });
    }
    reject([&] { payloadSize(zip, 8191); });
    auto identity = [](const Module& m) {
        return std::string("\x0a") + char(strlen(m.name)) + m.name + "\x10";
    };
    auto runtime = identity(modules[0]);
    auto vendor = identity(modules[4]);
    if (version(runtime + "\x01", modules[0]) != 1 ||
        version(vendor + "\x01\x78\x01", modules[4]) != 1) return 1;
    reject([&] { version(runtime, modules[0]); });
    reject([&] { version(runtime + char(0), modules[0]); });
    reject([&] { version(runtime + "\x01", modules[1]); });
    reject([&] { version(vendor + "\x01", modules[4]); });
    reject([&] { version(runtime + "\x01\x78\x01", modules[0]); });
    reject([&] { version(runtime + "\x01\x10\x02", modules[0]); });
    reject([&] { version(runtime + "\x01\x3a\x03z", modules[0]); });
    reject([&] { version(runtime + "\x81" + char(0), modules[0]); });
    reject([&] { version(runtime + std::string(10, '\xff'), modules[0]); });
    std::cout << "PASS aligned APEX header, module identities and 19 refused inputs\n";
}
