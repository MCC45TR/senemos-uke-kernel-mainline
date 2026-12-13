// SPDX-License-Identifier: MIT
#include "../../boot/image/provision/android-idle.hpp"

#include <cassert>

using namespace uke::provision;

int main(int argc, char **argv) {
    assert(argc == 2);
    Bytes command(32), merge(64);
    assert(!idle_misc(command, merge));
    merge[0] = 2;
    merge[1] = 0xb0;
    merge[2] = 0x0a;
    merge[3] = 0x74;
    merge[4] = 0x56;
    assert(idle_misc(command, merge));
    merge[6] = 1;
    assert(idle_misc(command, merge));
    for (const auto idx : {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 63U}) {
        auto bad = merge;
        bad[idx] = 0xff;
        assert(!idle_misc(command, bad));
    }
    command[0] = 'b';
    assert(!idle_misc(command, merge));
    assert(clean_f2fs_checkpoint("1"));
    assert(clean_f2fs_checkpoint("4041"));
    for (const auto *flags : {"", "0", "2", "3", "9", "11", "1001", "2001", "1junk", "fffffffff"})
        assert(!clean_f2fs_checkpoint(flags));

    const fs::path base(argv[1]);
    const File root(base, O_RDONLY | O_DIRECTORY);
    verify_ota_directory(root.fd);
    fs::create_directory(base / "test-directory");
    const File sample(base / "test-directory", O_RDONLY | O_DIRECTORY);
    assert(directory_entries(sample.fd).empty());
    for (const auto *name : {"snapshots", "state", "unexpected"})
        fs::create_directory(base / "test-directory" / name);
    const auto read_overflow = [&]() {
        try { static_cast<void>(directory_entries(sample.fd)); }
        catch (const std::runtime_error &) { return true; }
        return false;
    };
    assert(read_overflow());
    fs::create_directory_symlink(base / "test-directory", base / "ota");
    try { verify_ota_directory(root.fd); }
    catch (const std::runtime_error &) { return 0; }
    return 1;
}
