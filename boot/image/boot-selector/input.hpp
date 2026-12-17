// SPDX-License-Identifier: MIT
#pragma once

#include "state.hpp"
#include "screen.hpp"

#include <array>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <string_view>
#include <sys/ioctl.h>
#include <vector>

namespace uke::boot_selector {

inline constexpr std::int64_t short_press_usec = 1000000;

inline bool short_press(std::int64_t started, std::int64_t released) {
    return started >= 0 && released >= started && released - started < short_press_usec;
}

inline bool input_bit(const std::uint8_t *bits, unsigned index) {
    return (bits[index / 8] & (1U << (index % 8))) != 0;
}

inline bool menu_keys(std::string_view label) {
    return label == "gpio-keys" || label == "pmic_pwrkey" || label == "pmic pwrkey" || label == "pmic_resin";
}

// Type B multitouch. Commit only on release after a single uninterrupted
// contact. Losing synchronization disables touch for this short menu.
class TouchGesture {
public:
    TouchGesture(MenuGeometry panel, unsigned columns, unsigned rows, int slot)
        : panel_(panel), columns_(columns), rows_(rows), slot_(slot) {}

    Target event(unsigned type, unsigned code, int value) {
        if (type == EV_SYN && code == SYN_DROPPED) disabled_ = true;
        if (disabled_) return Target::none;
        if (type == EV_ABS && code == ABS_MT_SLOT) slot_ = value;
        if (slot_ < 0 || slot_ >= 32) {
            disabled_ = true;
            return Target::none;
        }
        const auto mask = std::uint32_t{1} << slot_;
        if (type == EV_ABS && code == ABS_MT_TRACKING_ID) {
            if (value >= 0) {
                if (contacts_ || releasing_) cancelled_ = true;
                contacts_ |= mask;
                active_ = unsigned(slot_);
            } else {
                contacts_ &= ~mask;
                releasing_ = !contacts_;
            }
        }
        if (type == EV_ABS && (contacts_ & mask)) {
            auto &position = positions_[unsigned(slot_)];
            if (code == ABS_MT_POSITION_X) position.x = value;
            if (code == ABS_MT_POSITION_Y) position.y = value;
        }
        if (type != EV_SYN || code != SYN_REPORT) return Target::none;
        if ((contacts_ || releasing_) && !cancelled_) {
            const auto &position = positions_[active_];
            if (position.x < 0 || position.y < 0 ||
                unsigned(position.x) >= columns_ || unsigned(position.y) >= rows_) {
                cancelled_ = true;
            } else {
                auto x = static_cast<unsigned>(std::uint64_t(position.x) * panel_.width / columns_);
                auto y = static_cast<unsigned>(std::uint64_t(position.y) * panel_.height / rows_);
                const auto target = panel_.hit(x, y);
                if (pressed_ == Target::none && !releasing_) pressed_ = target;
                if (target == Target::none || pressed_ != target) cancelled_ = true;
            }
        }
        if (releasing_) {
            const auto result = cancelled_ ? Target::none : pressed_;
            pressed_ = Target::none;
            releasing_ = cancelled_ = false;
            return result;
        }
        return Target::none;
    }

private:
    MenuGeometry panel_;
    unsigned columns_, rows_;
    int slot_;
    // Type B reports only changed axes, even after a tracking ID changes.
    // Retain only coordinates observed on this slot during this menu.
    struct Position { int x = -1, y = -1; };
    std::array<Position, 32> positions_{};
    unsigned active_ = 0;
    std::uint32_t contacts_ = 0;
    Target pressed_ = Target::none;
    bool releasing_ = false, cancelled_ = false, disabled_ = false;
};

class Controls {
public:
    explicit Controls(bool cover) {
        std::error_code error;
        auto entries = std::filesystem::directory_iterator("/dev/input", error);
        for (; !error && entries != std::filesystem::directory_iterator{}; entries.increment(error)) {
            const auto &entry = *entries;
            const auto file = entry.path().filename().string();
            if (file.rfind("event", 0) != 0 || file.size() == 5 ||
                file.find_first_not_of("0123456789", 5) != std::string::npos) continue;
            const auto fd = open(entry.path().c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) continue;
            std::array<char, 128> name{};
            const auto bytes = ioctl(fd, EVIOCGNAME(name.size()), name.data());
            const std::string_view label(name.data(), bytes > 0 && static_cast<std::size_t>(bytes) < name.size() ?
                strnlen(name.data(), static_cast<std::size_t>(bytes)) : 0);
            if (cover && label == "Uke Hall Lid") {
                std::array<std::uint8_t, (SW_MAX + 8) / 8> switches{};
                if (ioctl(fd, EVIOCGBIT(EV_SW, switches.size()), switches.data()) > 0 &&
                    input_bit(switches.data(), SW_LID) &&
                    ioctl(fd, EVIOCGSW(switches.size()), switches.data()) > 0) {
                    if (lid_seen_) lid_.reset();
                    else lid_ = input_bit(switches.data(), SW_LID);
                    lid_seen_ = true;
                }
            }
            if (!cover && menu_keys(label)) {
                std::array<std::uint8_t, (KEY_MAX + 8) / 8> keys{};
                if (ioctl(fd, EVIOCGBIT(EV_KEY, keys.size()), keys.data()) > 0 &&
                    (input_bit(keys.data(), KEY_VOLUMEUP) || input_bit(keys.data(), KEY_VOLUMEDOWN) ||
                     input_bit(keys.data(), KEY_POWER))) {
                    if (ioctl(fd, EVIOCGKEY(keys.size()), keys.data()) > 0 &&
                        input_bit(keys.data(), KEY_VOLUMEDOWN)) menu_held_ = true;
                    keys_.push_back({fd, POLLIN, 0});
                    continue;
                }
            }
            close(fd);
        }
    }

    ~Controls() {
        for (const auto &key : keys_) close(key.fd);
    }
    Controls(const Controls &) = delete;
    Controls &operator=(const Controls &) = delete;

    std::optional<bool> lid() const { return lid_; }
    bool keys_ready() const { return !keys_.empty(); }
    bool menu_held() const { return menu_held_; }

    void attach_touch(MenuGeometry panel) {
        std::error_code error;
        auto entries = std::filesystem::directory_iterator("/sys/class/input", error);
        for (; !error && entries != std::filesystem::directory_iterator{}; entries.increment(error)) {
            const auto &entry = *entries;
            const auto name = entry.path().filename().string();
            if (name.rfind("event", 0) || name.find_first_not_of("0123456789", 5) != name.npos) continue;
            std::error_code path_error;
            auto driver = std::filesystem::canonical(entry.path() / "device/device/driver", path_error);
            if (path_error || driver.filename() != "nt36532-uke-touch") continue;
            const int fd = open(("/dev/input/" + name).c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) continue;
            input_id id{};
            input_absinfo x{}, y{}, slot{};
            std::array<int, 33> ids{ABS_MT_TRACKING_ID};
            std::array<std::uint8_t, (INPUT_PROP_MAX + 8) / 8> properties{};
            if (ioctl(fd, EVIOCGID, &id) < 0 || id.bustype != BUS_SPI ||
                ioctl(fd, EVIOCGPROP(properties.size()), properties.data()) < 0 ||
                !input_bit(properties.data(), INPUT_PROP_DIRECT) ||
                ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &x) < 0 || x.minimum || x.maximum <= 0 ||
                ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &y) < 0 || y.minimum || y.maximum <= 0 ||
                !panel.matches(unsigned(x.maximum) + 1, unsigned(y.maximum) + 1) ||
                ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) < 0 || slot.minimum || slot.maximum < 0 ||
                slot.maximum >= 32 || ioctl(fd, EVIOCGMTSLOTS(sizeof(ids)), ids.data()) < 0 ||
                std::any_of(ids.begin() + 1, ids.begin() + 2 + slot.maximum, [](int v) { return v >= 0; })) {
                close(fd);
                continue;
            }
            if (touch_) {
                close(fd);
                close(touch_fd_);
                keys_.pop_back();
                touch_.reset();
                touch_fd_ = -1;
                return;
            }
            touch_.emplace(panel, unsigned(x.maximum) + 1, unsigned(y.maximum) + 1, slot.value);
            touch_fd_ = fd;
            keys_.push_back({fd, POLLIN, 0});
        }
    }

    enum class Event { idle, move, confirm, unavailable, android, fedora };

    Event wait(unsigned milliseconds) {
        if (keys_.empty()) return Event::unavailable;
        const auto ready = poll(keys_.data(), keys_.size(), static_cast<int>(milliseconds));
        if (ready == 0 || (ready < 0 && errno == EINTR)) return Event::idle;
        if (ready < 0) return Event::unavailable;
        for (auto &key : keys_) {
            if (key.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if (key.fd != touch_fd_) return Event::unavailable;
                close(key.fd);
                key.fd = -1;
                touch_.reset();
                continue;
            }
            if (!(key.revents & POLLIN)) continue;
            input_event event{};
            const auto bytes = read(key.fd, &event, sizeof(event));
            if (bytes != sizeof(event)) continue;
            if (key.fd == touch_fd_) {
                const auto target = touch_->event(event.type, event.code, event.value);
                if (target == Target::android) return Event::android;
                if (target == Target::fedora) return Event::fedora;
                continue;
            }
            if (event.type != EV_KEY) continue;
            if ((event.code == KEY_VOLUMEUP || event.code == KEY_VOLUMEDOWN) && event.value == 1)
                return Event::move;
            if (event.code != KEY_POWER) continue;
            if (event.input_event_sec < 0 || event.input_event_sec > INT64_MAX / 2000000 ||
                event.input_event_usec < 0 || event.input_event_usec >= 1000000) continue;
            const auto timestamp = static_cast<std::int64_t>(event.input_event_sec) * 1000000 + event.input_event_usec;
            if (event.value == 1) {
                power_down_ = timestamp;
                power_fd_ = key.fd;
            }
            if (event.value == 0 && power_down_ && power_fd_ == key.fd) {
                const bool pressed = short_press(*power_down_, timestamp);
                power_down_.reset();
                if (pressed) return Event::confirm;
            }
        }
        return Event::idle;
    }

private:
    std::vector<pollfd> keys_;
    std::optional<TouchGesture> touch_;
    int touch_fd_ = -1;
    bool menu_held_ = false;
    std::optional<bool> lid_;
    bool lid_seen_ = false;
    std::optional<std::int64_t> power_down_;
    int power_fd_ = -1;
};

} // namespace uke::boot_selector
