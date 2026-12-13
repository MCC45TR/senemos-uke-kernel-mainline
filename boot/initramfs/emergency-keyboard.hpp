// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace uke::keyboard {

struct Rect {
    int x, y, width, height;
    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
};

struct Key {
    Rect rect;
    std::string_view label;
    std::string_view bytes;
    char normal = 0;
    char shifted = 0;
};

class Layout {
    std::vector<Key> keys_;
    bool shift_ = false;
    bool ctrl_ = false;
    int top_;

public:
    Layout(int width, int height) : top_(height * 54 / 100) {
        const int rowHeight = (height - top_) / 5;
        const int inset = width / 160;
        const auto add = [&](int row, int& position, int units, std::string_view label,
                             std::string_view bytes, char normal = 0, char shifted = 0) {
            int left = width * position / 14;
            position += units;
            const int right = width * position / 14;
            keys_.push_back({{left + inset, top_ + row * rowHeight + inset,
                              right - left - inset * 2, rowHeight - inset * 2},
                             label, bytes, normal, shifted});
        };
        const auto letters = [&](int row, int& x, std::string_view normal, std::string_view shifted) {
            for (size_t i = 0; i < normal.size(); ++i)
                add(row, x, 1, {}, {}, normal[i], shifted[i]);
        };
        int x = 0;
        letters(0, x, "`1234567890-=", "~!@#$%^&*()_+");
        add(0, x, 1, "Del", "\x1b[3~");
        x = 0;
        add(1, x, 1, "Tab", "\t");
        letters(1, x, "qwertyuiop[]\\", "QWERTYUIOP{}|");
        x = 0;
        add(2, x, 1, "Esc", "\x1b");
        letters(2, x, "asdfghjkl;'", "ASDFGHJKL:\"");
        add(2, x, 2, "Enter", "\r");
        x = 0;
        add(3, x, 2, "Shift", {});
        letters(3, x, "zxcvbnm,./", "ZXCVBNM<>?");
        add(3, x, 2, "Backspace", "\x7f");
        x = 0;
        add(4, x, 1, "Ctrl", {});
        add(4, x, 4, "Space", " ");
        add(4, x, 1, "Left", "\x1b[D");
        add(4, x, 1, "Down", "\x1b[B");
        add(4, x, 1, "Up", "\x1b[A");
        add(4, x, 1, "Right", "\x1b[C");
        add(4, x, 1, "Ctrl+C", "\x03");
        add(4, x, 4, "Continue (Ctrl+D)", "\x04");
    }

    int top() const { return top_; }
    const std::vector<Key>& keys() const { return keys_; }

    int hit(int x, int y) const {
        for (size_t i = 0; i < keys_.size(); ++i)
            if (keys_[i].rect.contains(x, y))
                return static_cast<int>(i);
        return -1;
    }

    bool active(const Key& key) const {
        return (key.label == "Shift" && shift_) || (key.label == "Ctrl" && ctrl_);
    }

    std::string label(const Key& key) const {
        return key.normal ? std::string(1, shift_ ? key.shifted : key.normal) : std::string(key.label);
    }

    std::string press(int index, bool applicationCursor = false) {
        const auto& key = keys_.at(static_cast<size_t>(index));
        if (key.label == "Shift") {
            shift_ = !shift_;
            return {};
        }
        if (key.label == "Ctrl" && key.bytes.empty()) {
            ctrl_ = !ctrl_;
            return {};
        }
        std::string bytes = key.normal ? label(key) : std::string(key.bytes);
        if (ctrl_ && bytes.size() == 1) {
            const char c = bytes[0];
            if ((c >= '@' && c <= '_') || (c >= 'a' && c <= 'z'))
                bytes[0] = c & 0x1f;
            else if (c == ' ')
                bytes[0] = '\0';
        }
        if (applicationCursor && bytes.size() == 3 && bytes[0] == '\x1b' && bytes[1] == '[')
            bytes[1] = 'O';
        ctrl_ = shift_ = false;
        return bytes;
    }
};

// Report one key only when a single contact was pressed and released on it.
class Tap {
    int key_ = -1;
    bool armed_ = false;
    bool pressed_ = false;

public:
    void reset() { key_ = -1; armed_ = pressed_ = false; }

    int update(int contacts, int key) {
        if (contacts == 0) {
            const int result = armed_ && pressed_ ? key_ : -1;
            armed_ = true;
            pressed_ = false;
            key_ = -1;
            return result;
        }
        if (!armed_ || contacts != 1) {
            reset();
            return -1;
        }
        if (!pressed_) {
            key_ = key;
            pressed_ = true;
        } else if (key_ != key) {
            reset();
        }
        return -1;
    }
};

} // namespace uke::keyboard
