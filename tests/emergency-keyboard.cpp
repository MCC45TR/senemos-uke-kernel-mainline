// SPDX-License-Identifier: MIT
#include "emergency-keyboard.hpp"
#include <cassert>
#include <pty.h>
#include <unistd.h>

int main() {
    uke::keyboard::Layout layout(3200, 2136);
    const auto key = [&](std::string_view label) {
        for (const auto& button : layout.keys())
            if (layout.label(button) == label)
                return layout.hit(button.rect.x + 1, button.rect.y + 1);
        assert(false);
        return -1;
    };
    assert(layout.hit(200, 50) == -1);
    assert(layout.press(key("a")) == "a");
    assert(layout.press(key("Shift")).empty());
    assert(layout.press(key("A")) == "A");
    assert(layout.press(key("Shift")).empty());
    assert(layout.press(key("$")) == "$");
    assert(layout.press(key("Ctrl")).empty());
    assert(layout.press(key("c")) == "\x03");
    assert(layout.press(key("Continue (Ctrl+D)")) == "\x04");
    assert(layout.press(key("Backspace")) == "\x7f");
    assert(layout.press(key("Del")) == "\x1b[3~");
    assert(layout.press(key("Left")) == "\x1b[D");
    assert(layout.press(key("Left"), true) == "\x1bOD");

    uke::keyboard::Tap tap;
    auto a = key("a");
    auto b = key("b");
    assert(tap.update(1, a) == -1 && tap.update(0, -1) == -1);
    assert(tap.update(1, a) == -1 && tap.update(0, -1) == a);
    assert(tap.update(1, a) == -1 && tap.update(1, b) == -1 && tap.update(0, -1) == -1);
    assert(tap.update(1, a) == -1 && tap.update(2, a) == -1 && tap.update(0, -1) == -1);
    assert(tap.update(1, a) == -1);
    tap.reset();
    assert(tap.update(0, -1) == -1);

    int master, slave;
    assert(openpty(&master, &slave, nullptr, nullptr, nullptr) == 0);
    for (auto name : {"a", "b", "Enter"}) {
        const auto bytes = layout.press(key(name));
        assert(write(master, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size()));
    }
    char line[32];
    assert(read(slave, line, sizeof(line)) == 3);
    assert(std::string_view(line, 3) == "ab\n");
    const auto eof = layout.press(key("Continue (Ctrl+D)"));
    assert(write(master, eof.data(), eof.size()) == 1);
    assert(read(slave, line, sizeof(line)) == 0);
    close(slave);
    close(master);
}
