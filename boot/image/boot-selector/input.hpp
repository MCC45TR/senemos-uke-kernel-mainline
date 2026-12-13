// SPDX-License-Identifier: MIT
#pragma once

#include "state.hpp"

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

class Controls {
public:
    explicit Controls(bool cover) {
        std::error_code error;
        auto entries = std::filesystem::directory_iterator("/dev/input", error);
        for (const auto &entry : entries) {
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
            if (!cover && (label == "gpio-keys" || label == "pmic_pwrkey" || label == "pmic pwrkey")) {
                std::array<std::uint8_t, (KEY_MAX + 8) / 8> keys{};
                if (ioctl(fd, EVIOCGBIT(EV_KEY, keys.size()), keys.data()) > 0 &&
                    (input_bit(keys.data(), KEY_VOLUMEUP) || input_bit(keys.data(), KEY_VOLUMEDOWN) ||
                     input_bit(keys.data(), KEY_POWER))) {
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

    enum class Event { idle, move, confirm, unavailable };

    Event wait(unsigned milliseconds) {
        if (keys_.empty()) return Event::unavailable;
        const auto ready = poll(keys_.data(), keys_.size(), static_cast<int>(milliseconds));
        if (ready == 0 || (ready < 0 && errno == EINTR)) return Event::idle;
        if (ready < 0) return Event::unavailable;
        for (auto &key : keys_) {
            if (key.revents & (POLLERR | POLLHUP | POLLNVAL)) return Event::unavailable;
            if (!(key.revents & POLLIN)) continue;
            input_event event{};
            const auto bytes = read(key.fd, &event, sizeof(event));
            if (bytes != sizeof(event)) continue;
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
    std::optional<bool> lid_;
    bool lid_seen_ = false;
    std::optional<std::int64_t> power_down_;
    int power_fd_ = -1;
};

} // namespace uke::boot_selector
