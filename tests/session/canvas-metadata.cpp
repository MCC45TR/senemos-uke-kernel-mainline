// SPDX-License-Identifier: MIT
// Host-only read-only Bionic test input. No property service or device access.
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {
static_assert(std::endian::native == std::endian::little);
using Word = std::uint32_t;
// Bionic prop_area header followed by the root node and dirty backup.
std::array<Word, 32768> data{};
Word* trie = data.data() + 32;
Word used = 20 + 92;

Word reserve(Word bytes) {
    Word pos = used;
    used += (bytes + 3) & ~3u;
    if (used > sizeof(data) - 128) std::abort();
    return pos;
}

// Offsets are byte counts relative to the trie. Each node stores length,
// property offset, left, right and child offsets followed by its name.
void put(std::string_view name, std::string_view value) {
    auto key = name;
    Word* node = trie;
    for (;;) {
        const auto dot = key.find('.');
        auto part = key.substr(0, dot);
        Word* edge = node + 4;
        while (*edge) {
            node = trie + *edge / 4;
            std::string_view other(reinterpret_cast<char*>(node + 5), node[0]);
            if (part == other) break;
            bool before = part.size() == other.size() ? part < other : part.size() < other.size();
            edge = node + (before ? 2 : 3);
        }
        if (!*edge) {
            *edge = reserve(21 + part.size());
            node = trie + *edge / 4;
            node[0] = part.size();
            std::memcpy(node + 5, part.data(), part.size());
        }
        if (dot == key.npos) break;
        key.remove_prefix(dot + 1);
    }
    // One serial word, a 92-byte short value and a terminated full name.
    if (value.size() >= 92 || node[1]) std::abort();
    node[1] = reserve(97 + name.size());
    Word* prop = trie + node[1] / 4;
    prop[0] = value.size() << 24;
    std::memcpy(prop + 1, value.data(), value.size());
    std::memcpy(prop + 24, name.data(), name.size());
}
}

int main() {
    put("ro.product.cpu.abilist", "arm64-v8a");
    put("ro.product.cpu.abilist64", "arm64-v8a");
    put("ro.build.version.sdk", "37");
    put("ro.build.version.sdk_full", "37.0");
    put("ro.build.version.all_codenames", "REL");
    put("ro.build.version.release", "17");
    put("ro.build.version.codename", "REL");
    data[0] = used;
    data[2] = 0x504f5250;
    data[3] = 0xfc6ed0ab;
    return std::fwrite(data.data(), sizeof(data), 1, stdout) == 1 ? 0 : 1;
}
