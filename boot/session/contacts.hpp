// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace uke::session::contacts {
// UKT1 shares the ordered, per-view channel with configure and consumed.
// Units are 1/256 pixel, thousandths of pressure and hundredths of a degree.
// Neither a task number nor an Android display ID is accepted from this wire.
inline constexpr uint32_t tag = 0x31544b55;
enum Tool : int32_t { finger = 1, pen, eraser };
enum Phase : int32_t { down = 1, move, up, stationary };
struct Point {
    int32_t id, phase, x, y, pressure;
};
struct Sample {
    int32_t tool, count, tiltX, tiltY;
    Point points[16];
};
struct Packet {
    uint32_t magic = tag;
    uint32_t reserved = 0;
    uint64_t view = 0, revision = 0, serial = 0;
    Sample sample{};

    bool descriptor() const { return false; }
    bool valid() const {
        const auto& s = sample;
        if (magic != tag || reserved || !view || !revision || !serial ||
            view > INT64_MAX || revision > INT64_MAX || serial > INT64_MAX ||
            s.tool < finger || s.tool > eraser || s.count < 0 ||
            s.count > (s.tool == finger ? 16 : 1) ||
            s.tiltX < -9000 || s.tiltX > 9000 || s.tiltY < -9000 || s.tiltY > 9000 ||
            ((!s.count || s.tool == finger) && (s.tiltX || s.tiltY))) return false;
        for (int i = 0; i < 16; ++i) {
            const auto& p = s.points[i];
            if (i >= s.count) {
                if (p.id || p.phase || p.x || p.y || p.pressure) return false;
                continue;
            }
            if (p.id < 0 || p.phase < down || p.phase > stationary ||
                p.x < 0 || p.x >= 8192 * 256 || p.y < 0 || p.y >= 8192 * 256 ||
                p.pressure < 0 || p.pressure > 1000) return false;
            for (int j = 0; j < i; ++j) if (s.points[j].id == p.id) return false;
        }
        return true;
    }
};
static_assert(sizeof(Point) == 20 && sizeof(Sample) == 336 && sizeof(Packet) == 368);
} // namespace uke::session::contacts
