// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace uke::session::rom {
inline constexpr std::array roles{"system", "system_ext", "product", "vendor", "odm"};
inline bool identifier(std::string_view name) {
    constexpr auto first = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    return !name.empty() && name.size() <= 64 && name.find_first_of(first) == 0 &&
           name.find_first_not_of(std::string(first) + "_.-") == name.npos;
}

struct Volume {
    uint64_t bytes, blocks;
    std::string digest, salt;
};

// The release pin authenticates the entire byte string before parsing.
// Never populate a device-mapper table from the guest's AVB footer.
class Layout final {
    std::array<Volume, roles.size()> images{};
    std::string first, second;
public:
    explicit Layout(std::string_view text, std::string_view selected) {
        auto check = [](bool valid) {
            if (!valid) throw std::invalid_argument("invalid Android root layout");
        };
        auto field = [&](char delimiter = ' ') {
            const auto end = text.find(delimiter);
            check(end != text.npos && end > 0);
            const auto value = text.substr(0, end);
            text.remove_prefix(end + 1);
            return value;
        };
        auto hex = [&](char delimiter = ' ') {
            auto value = field(delimiter);
            check(value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos);
            return std::string(value);
        };
        auto size = [&] {
            uint64_t result = 0;
            const auto value = field();
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, result);
            check(parsed.ec == std::errc{} && parsed.ptr == end && value.front() != '0' &&
                  result % 4096 == 0 && result <= (32ULL << 30));
            return result;
        };
        check(text.size() <= 2048 && identifier(selected) && field() == "uke-root-v1" &&
              field() == selected && field() == "android17");
        first = hex();
        second = hex('\n');
        for (size_t i = 0; i < images.size(); ++i) {
            check(field() == roles[i]);
            const auto bytes = size(), data = size(), tree = size();
            check(data >= 8192 && bytes >= data + tree);
            // SHA-256, 4096-byte blocks, no superblock between data and tree.
            uint64_t levels = 0;
            for (auto n = data / 4096; n > 1;) {
                n = (n + 127) / 128;
                levels += n;
            }
            check(tree == levels * 4096);
            images[i] = {bytes, data / 4096, hex(), hex('\n')};
            for (size_t j = 0; j < i; ++j) check(images[j].digest != images[i].digest);
        }
        check(text.empty());
    }
    const Volume& at(size_t i) const { return images.at(i); }
    const std::string& firstInit() const { return first; }
    const std::string& secondInit() const { return second; }
};
} // namespace uke::session::rom
