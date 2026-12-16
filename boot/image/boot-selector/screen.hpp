// SPDX-License-Identifier: MIT
#pragma once

#include "state.hpp"

#include <algorithm>
#include <fcntl.h>
#include <linux/fb.h>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace uke::boot_selector {

struct MenuGeometry {
    unsigned width, height;
    unsigned scale() const { return std::clamp(std::min(width, height) / 210U, 3U, 16U); }
    unsigned row(Target target) const { return height / 2 - (target == Target::fedora ? 14U * scale() : 0); }
    bool matches(unsigned columns, unsigned rows) const {
        const auto a = std::uint64_t(columns) * height;
        const auto b = std::uint64_t(rows) * width;
        return columns && rows && (a > b ? a - b : b - a) <= b / 25;
    }
    Target hit(unsigned x, unsigned y) const {
        const auto unit = scale();
        if (x < width / 2 - 25 * unit || x >= width / 2 + 25 * unit) return Target::none;
        for (auto target : {Target::fedora, Target::android}) {
            if (y >= row(target) - 2 * unit && y < row(target) + 9 * unit) return target;
        }
        return Target::none;
    }
};

// Original 5×7 glyphs for the two boot entries and countdown digits.
inline std::array<std::uint8_t, 7> glyph(char value) {
    switch (value) {
    case 'A': return {14, 17, 17, 31, 17, 17, 17};
    case 'D': return {30, 17, 17, 17, 17, 17, 30};
    case 'E': return {31, 16, 16, 30, 16, 16, 31};
    case 'F': return {31, 16, 16, 30, 16, 16, 16};
    case 'I': return {31, 4, 4, 4, 4, 4, 31};
    case 'N': return {17, 25, 21, 19, 17, 17, 17};
    case 'O': return {14, 17, 17, 17, 17, 17, 14};
    case 'R': return {30, 17, 17, 30, 20, 18, 17};
    case '0': return {14, 17, 19, 21, 25, 17, 14};
    case '1': return {4, 12, 4, 4, 4, 4, 14};
    case '2': return {14, 17, 1, 2, 4, 8, 31};
    case '3': return {30, 1, 1, 14, 1, 1, 30};
    case '4': return {2, 6, 10, 18, 31, 2, 2};
    case '5': return {31, 16, 16, 30, 1, 1, 30};
    case '6': return {14, 16, 16, 30, 17, 17, 14};
    case '7': return {31, 1, 2, 4, 8, 8, 8};
    case '8': return {14, 17, 17, 14, 17, 17, 14};
    case '9': return {14, 17, 17, 15, 1, 1, 14};
    default: return {};
    }
}

class Screen {
public:
    Screen() {
        fd_ = open("/dev/fb0", O_RDWR | O_NOFOLLOW | O_CLOEXEC);
        if (fd_ < 0) return;
        fb_fix_screeninfo fixed{};
        fb_var_screeninfo geometry{};
        if (ioctl(fd_, FBIOGET_FSCREENINFO, &fixed) < 0 || ioctl(fd_, FBIOGET_VSCREENINFO, &geometry) < 0 ||
            fixed.type != FB_TYPE_PACKED_PIXELS || fixed.visual != FB_VISUAL_TRUECOLOR ||
            geometry.bits_per_pixel != 32 || geometry.xres < 320 || geometry.yres < 240 ||
            geometry.xres > 8192 || geometry.yres > 8192 || geometry.xoffset || geometry.yoffset ||
            geometry.red.length != 8 || geometry.green.length != 8 || geometry.blue.length != 8 ||
            fixed.line_length % sizeof(std::uint32_t) || fixed.line_length < geometry.xres * 4 ||
            static_cast<std::uint64_t>(fixed.line_length) * geometry.yres > fixed.smem_len)
            return;
        size_ = static_cast<std::size_t>(fixed.line_length) * geometry.yres;
        void *memory = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (memory == MAP_FAILED) return;
        pixels_ = static_cast<std::uint32_t *>(memory);
        width_ = geometry.xres;
        height_ = geometry.yres;
        stride_ = fixed.line_length / sizeof(std::uint32_t);
        scale_ = layout().scale();
    }

    ~Screen() {
        if (pixels_) {
            rectangle(0, 0, width_, height_, 0);
            munmap(pixels_, size_);
        }
        if (fd_ >= 0) close(fd_);
    }
    Screen(const Screen &) = delete;
    Screen &operator=(const Screen &) = delete;

    bool ready() const { return pixels_ != nullptr; }
    MenuGeometry layout() const { return {width_, height_}; }

    void show(Target selected, unsigned seconds) {
        if (!painted_) {
            rectangle(0, 0, width_, height_, 0);
            painted_ = true;
        }
        if (selected != selected_) {
            entry("FEDORA", layout().row(Target::fedora), selected == Target::fedora);
            entry("ANDROID", layout().row(Target::android), selected == Target::android);
            selected_ = selected;
        }
        const unsigned y = height_ / 2 + 19 * scale_;
        rectangle(width_ / 2 - 8 * scale_, y, 16 * scale_, 7 * scale_, 0);
        text(std::to_string(seconds), y, 0x00aaaaaaU);
    }

private:
    void rectangle(unsigned x, unsigned y, unsigned width, unsigned height, std::uint32_t value) {
        for (unsigned row = y; row < y + height; ++row)
            std::fill_n(pixels_ + row * stride_ + x, width, value);
    }

    void text(std::string_view label, unsigned y, std::uint32_t value) {
        const auto cells = static_cast<unsigned>(label.size()) * 6 - 1;
        unsigned x = (width_ - cells * scale_) / 2;
        for (const auto letter : label) {
            const auto rows = glyph(letter);
            for (unsigned row = 0; row < rows.size(); ++row)
                for (unsigned column = 0; column < 5; ++column)
                    if (rows[row] & (1U << (4U - column)))
                        rectangle(x + column * scale_, y + row * scale_, scale_, scale_, value);
            x += 6U * scale_;
        }
    }

    void entry(std::string_view label, unsigned y, bool selected) {
        rectangle(width_ / 2 - 25U * scale_, y - 2U * scale_, 50U * scale_, 11U * scale_,
                  selected ? 0x00eeeeeeU : 0);
        text(label, y, selected ? 0 : 0x00ccccccU);
    }

    int fd_ = -1;
    std::uint32_t *pixels_ = nullptr;
    std::size_t size_ = 0;
    unsigned width_ = 0;
    unsigned height_ = 0;
    std::size_t stride_ = 0;
    unsigned scale_ = 0;
    bool painted_ = false;
    Target selected_ = Target::none;
};

} // namespace uke::boot_selector
