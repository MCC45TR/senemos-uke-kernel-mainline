// SPDX-License-Identifier: MIT
#include "../../boot/session/documents.hpp"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using uke::session::Documents;

static void verify(bool ok) {
    if (!ok) throw std::runtime_error("document isolation check failed");
}

static void denied(auto operation, int code) {
    try { operation(); }
    catch (const std::system_error& err) {
        if (err.code().value() != code) throw;
        return;
    }
    throw std::runtime_error("unexpected access");
}

int main() try {
    verify(fs::create_directory("documents-test-root"));
    fs::current_path("documents-test-root");
    verify(fs::create_directory("media"));
    const int fd = open("media", O_DIRECTORY | O_CLOEXEC | O_RDONLY);
    verify(fd >= 0);
    denied([] { Documents invalid(AT_FDCWD, Documents::Access::read); }, EINVAL);
    Documents rw(fd, Documents::Access::create);
    Documents ro(fd, Documents::Access::read);
    close(fd);
    const std::string leaf = "İstanbul ğüşöç 你好.txt";
    const std::array<unsigned char, 5> data{0, 42, 123, 0, 255};
    std::array<unsigned char, 5> buffer{};
    auto one = rw.create(leaf);
    auto two = rw.create(leaf);
    one.append(data);
    two.append(buffer);
    verify(fs::is_empty("media"));
    one.publish();
    denied([&] { two.publish(); }, EEXIST);
    denied([&] { one.append(data); }, EACCES);
    denied([&] { ro.create("denied"); }, EACCES);
    auto reader = ro.openDocument(leaf);
    verify(reader.size() == 5);
    verify(reader.read(0, buffer) == data.size() && buffer == data);
    verify(reader.read(4, buffer) == 1 && buffer[0] == 255);
    denied([&] { reader.read(-1, buffer); }, EINVAL);
    std::ofstream("outside") << "private";
    fs::create_symlink("../outside", "media/shortcut");
    fs::create_hard_link("outside", "media/alias");
    auto conflict = rw.create("shortcut");
    conflict.append(data);
    denied([&] { conflict.publish(); }, EEXIST);
    verify(fs::is_symlink("media/shortcut") && fs::file_size("outside") == 7);
    verify(mkfifo("media/fifo", 0600) == 0);
    denied([&] { ro.openDocument("shortcut"); }, ELOOP);
    denied([&] { ro.openDocument("alias"); }, EACCES);
    denied([&] { ro.openDocument("fifo"); }, EACCES);
    for (auto name : {"../outside", "/outside", ".hidden", "sub/path", ""}) {
        denied([&] { ro.openDocument(name); }, EINVAL);
        denied([&] { rw.create(name); }, EINVAL);
    }
    denied([&] { rw.create(std::string("a\0b", 3)); }, EINVAL);
    constexpr off_t offset = 5LL << 30;
    {
        std::ofstream large("media/large");
        large.seekp(offset).put('S');
        verify(bool(large));
    }
    auto sparse = ro.openDocument("large");
    verify(sparse.read(offset, buffer) == 1 && buffer[0] == 'S');
    fs::resize_file(fs::path("media") / leaf, 3);
    denied([&] { reader.read(0, buffer); }, ESTALE);
    auto pending = rw.create("pending");
    pending.append(data);
    auto current = ro.openDocument(leaf);
    verify(current.read(0, buffer) == 3);
    rw.revoke();
    denied([&] { pending.append(data); }, EACCES);
    denied([&] { pending.publish(); }, EACCES);
    verify(!fs::exists("media/pending") && current.read(0, buffer) == 3);
    ro.revoke();
    denied([&] { current.read(0, buffer); }, EACCES);
    denied([&] { current.size(); }, EACCES);
    denied([&] { ro.openDocument(leaf); }, EACCES);
    for (const auto& entry : fs::directory_iterator("/proc/self/fd")) {
        auto target = fs::read_symlink(entry);
        verify(!target.string().starts_with((fs::current_path() / "media").string()));
    }
    std::cout << "PASS atomic creation, conflict, Unicode, private path refusal, change and revocation\n";
    return 0;
} catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
}
