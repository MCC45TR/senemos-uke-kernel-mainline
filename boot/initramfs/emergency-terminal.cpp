// SPDX-License-Identifier: MIT
#include "emergency-keyboard.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <fcntl.h>
#include <libevdev/libevdev.h>
#include <libtsm.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

namespace {
using uke::keyboard::Layout;
using uke::keyboard::Rect;
using uke::keyboard::Tap;

constexpr char sulogin[] = "/usr/bin/sulogin";
constexpr auto dark = 0x101719u;
constexpr auto light = 0xf3f8f7u;

void require(bool valid, const char* message) {
    if (!valid)
        throw std::runtime_error(message);
}

struct File {
    int fd = -1;
    explicit File(int value) : fd(value) {}
    ~File() { if (fd >= 0) close(fd); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

int activeConsole() {
    File control(open("/dev/tty0", O_RDONLY | O_NOCTTY | O_CLOEXEC));
    vt_stat current{};
    require(control.fd >= 0 && ioctl(control.fd, VT_GETSTATE, &current) == 0 &&
            current.v_active > 0 && current.v_active <= 63, "no active console");
    return current.v_active;
}

class Console {
    File tty_;
    bool graphics_ = false;

public:
    termios original{};
    explicit Console(int number)
        : tty_(open(("/dev/tty" + std::to_string(number)).c_str(),
                   O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC)) {
        int mode = 0;
        require(tty_.fd >= 0 && tcgetattr(tty_.fd, &original) == 0 &&
                ioctl(tty_.fd, KDGETMODE, &mode) == 0 && mode == KD_TEXT,
                "the active VT is unavailable");
    }

    int fd() const { return tty_.fd; }
    bool isActive(int number) const {
        vt_stat current{};
        return ioctl(tty_.fd, VT_GETSTATE, &current) == 0 && current.v_active == number;
    }

    void activate() {
        auto raw = original;
        cfmakeraw(&raw);
        require(tcsetattr(tty_.fd, TCSANOW, &raw) == 0, "cannot read VT input");
        graphics_ = true;
        require(ioctl(tty_.fd, KDSETMODE, KD_GRAPHICS) == 0, "cannot reserve the console display");
    }

    ~Console() {
        if (graphics_) {
            ioctl(tty_.fd, KDSETMODE, KD_TEXT);
            tcsetattr(tty_.fd, TCSANOW, &original);
        }
    }
};

class Font {
    std::array<unsigned char, 512 * 32 * 4> data_{};
    std::array<uint16_t, 65536> glyphs_{};
    unsigned glyphCount_ = 0;

public:
    unsigned width = 0, height = 0;

    explicit Font(int tty) {
        console_font_op op{KD_FONT_OP_GET, 0, 32, 32, 512, data_.data()};
        require(ioctl(tty, KDFONTOP, &op) == 0 && op.width > 0 && op.width <= 32 &&
                op.height > 0 && op.height <= 32 && op.charcount >= 128 && op.charcount <= 512,
                "cannot read the console font");
        width = op.width;
        height = op.height;
        glyphCount_ = op.charcount;
        glyphs_.fill('?');
        for (unsigned i = 0; i < 128; ++i)
            glyphs_[i] = static_cast<uint16_t>(i);
        std::vector<unipair> entries(65535);
        unimapdesc map{static_cast<unsigned short>(entries.size()), entries.data()};
        if (ioctl(tty, GIO_UNIMAP, &map) == 0)
            for (unsigned i = 0; i < map.entry_ct; ++i)
                if (entries[i].fontpos < glyphCount_)
                    glyphs_[entries[i].unicode] = entries[i].fontpos;
    }

    bool pixel(uint32_t character, unsigned x, unsigned y) const {
        const unsigned index = character < glyphs_.size() ? glyphs_[character] : glyphs_['?'];
        const unsigned stride = (width + 7) / 8;
        return (data_[(index * 32 + y) * stride + x / 8] & (0x80u >> (x % 8))) != 0;
    }
};

class Display {
    File fb_;
    fb_fix_screeninfo fixed_{};
    fb_var_screeninfo mode_{};
    unsigned char* pixels_ = nullptr;

    uint32_t pack(uint32_t rgb) const {
        unsigned alpha = mode_.transp.length == 8 ? 255u << mode_.transp.offset : 0;
        return (((rgb >> 16) & 255u) << mode_.red.offset) |
               (((rgb >> 8) & 255u) << mode_.green.offset) |
               ((rgb & 255u) << mode_.blue.offset) | alpha;
    }

    uint32_t* row(int y) const {
        return reinterpret_cast<uint32_t*>(pixels_ + (y + mode_.yoffset) * fixed_.line_length) + mode_.xoffset;
    }

public:
    explicit Display(int console) : fb_([&] {
        File first(open("/dev/fb0", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
        fb_con2fbmap mapping{static_cast<uint32_t>(console), 0};
        require(first.fd >= 0 && ioctl(first.fd, FBIOGET_CON2FBMAP, &mapping) == 0 && mapping.framebuffer <= 16,
                "no framebuffer for the active console");
        return open(("/dev/fb" + std::to_string(mapping.framebuffer)).c_str(),
                    O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    }()) {
        require(fb_.fd >= 0 && ioctl(fb_.fd, FBIOGET_FSCREENINFO, &fixed_) == 0 &&
                ioctl(fb_.fd, FBIOGET_VSCREENINFO, &mode_) == 0, "cannot read the framebuffer format");
        const auto channel = [](const fb_bitfield& field) {
            return field.length == 8 && field.offset <= 24 && field.msb_right == 0;
        };
        require(fixed_.type == FB_TYPE_PACKED_PIXELS && fixed_.visual == FB_VISUAL_TRUECOLOR &&
                mode_.bits_per_pixel == 32 && !mode_.grayscale && channel(mode_.red) &&
                channel(mode_.green) && channel(mode_.blue) &&
                (mode_.transp.length == 0 || channel(mode_.transp)) &&
                mode_.xres >= 800 && mode_.xres <= 4096 && mode_.yres >= 480 && mode_.yres <= 4096 &&
                fixed_.line_length % 4 == 0 &&
                (uint64_t(mode_.xoffset) + mode_.xres) * 4 <= fixed_.line_length &&
                (uint64_t(mode_.yoffset) + mode_.yres) * fixed_.line_length <= fixed_.smem_len &&
                fixed_.smem_len <= 128u * 1024u * 1024u, "unsupported console framebuffer");
        auto* mapped = mmap(nullptr, fixed_.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_.fd, 0);
        require(mapped != MAP_FAILED, "cannot map the console framebuffer");
        pixels_ = static_cast<unsigned char*>(mapped);
    }

    int width() const { return static_cast<int>(mode_.xres); }
    int height() const { return static_cast<int>(mode_.yres); }

    void fill(Rect box, uint32_t color) const {
        const auto x1 = std::clamp(box.x, 0, width());
        const auto x2 = std::clamp(box.x + box.width, 0, width());
        const auto y1 = std::clamp(box.y, 0, height());
        const auto y2 = std::clamp(box.y + box.height, 0, height());
        for (int y = y1; y < y2; ++y)
            if (x2 > x1)
                std::fill(row(y) + x1, row(y) + x2, pack(color));
    }

    void glyph(const Font& font, uint32_t code, int x, int y, unsigned scale, uint32_t color) const {
        if (x < 0 || y < 0 || x + int(font.width * scale) > width() || y + int(font.height * scale) > height())
            return;
        const auto pixel = pack(color);
        for (unsigned j = 0; j < font.height; ++j)
            for (unsigned i = 0; i < font.width; ++i)
                if (font.pixel(code, i, j))
                    for (unsigned sy = 0; sy < scale; ++sy)
                        std::fill_n(row(y + int(j * scale + sy)) + x + i * scale, scale, pixel);
    }

    void showKeyboard(const Font& font, const Layout& layout) const {
        fill({0, layout.top(), width(), height() - layout.top()}, dark);
        for (const auto& key : layout.keys()) {
            fill(key.rect, layout.active(key) ? 0x226c61u : (key.label.starts_with("Continue") ? 0x204945u : 0x27363au));
            auto text = layout.label(key);
            if (static_cast<int>(text.size() * font.width) > key.rect.width - 6) {
                if (key.label == "Backspace") text = "Bksp";
                if (key.label == "Continue (Ctrl+D)") text = "Ctrl+D";
                if (key.label == "Ctrl+C") text = "^C";
                if (key.label == "Left") text = "<";
                if (key.label == "Right") text = ">";
                if (key.label == "Down") text = "v";
                if (key.label == "Ctrl") text = "^";
            }
            if (static_cast<int>(text.size() * font.width) > key.rect.width - 6)
                continue;
            const int scale = std::max(1, std::min((key.rect.width - 6) / int(font.width * text.size()),
                                                  (key.rect.height - 6) / int(font.height)));
            int x = key.rect.x + (key.rect.width - int(text.size() * font.width * scale)) / 2;
            const int y = key.rect.y + (key.rect.height - int(font.height * scale)) / 2;
            for (unsigned char c : text) {
                glyph(font, c, x, y, scale, light);
                x += int(font.width) * scale;
            }
        }
    }

    ~Display() { if (pixels_) munmap(pixels_, fixed_.smem_len); }
};

struct Evdev {
    File input;
    std::unique_ptr<libevdev, decltype(&libevdev_free)> device{nullptr, libevdev_free};

    explicit Evdev(int fd) : input(fd) {
        libevdev* opened = nullptr;
        if (libevdev_new_from_fd(input.fd, &opened) >= 0)
            device.reset(opened);
    }

    bool usable() const {
        return device && libevdev_get_id_bustype(device.get()) == BUS_SPI &&
               libevdev_has_property(device.get(), INPUT_PROP_DIRECT) &&
               libevdev_get_num_slots(device.get()) > 0 && libevdev_get_num_slots(device.get()) <= 32 &&
               libevdev_has_event_code(device.get(), EV_ABS, ABS_MT_POSITION_X) &&
               libevdev_has_event_code(device.get(), EV_ABS, ABS_MT_POSITION_Y);
    }
};

std::unique_ptr<Evdev> touchscreen() {
    std::unique_ptr<Evdev> result;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/input")) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("event"))
            continue;
        std::error_code error;
        const auto driver = std::filesystem::canonical(entry.path() / "device/device/driver", error);
        if (error || driver.filename() != "nt36532-uke-touch")
            continue;
        const int fd = open(("/dev/input/" + name).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            continue;
        auto candidate = std::make_unique<Evdev>(fd);
        if (!candidate->usable())
            continue;
        require(!result, "ambiguous Uke touchscreen");
        result = std::move(candidate);
    }
    return result;
}

struct Screen {
    const Display& display;
    const Font& font;
    const unsigned scale;
    tsm_age_t age = 0;

    static int cell(tsm_screen*, uint64_t, const uint32_t* text, size_t size, unsigned cells,
                    unsigned x, unsigned y, const tsm_screen_attr* attr, tsm_age_t age, void* data) {
        auto& self = *static_cast<Screen*>(data);
        if (!cells || (self.age && age && age <= self.age))
            return 0;
        const int fw = self.font.width * self.scale;
        const int fh = self.font.height * self.scale;
        uint32_t foreground = uint32_t(attr->fr) << 16 | uint32_t(attr->fg) << 8 | attr->fb;
        uint32_t background = uint32_t(attr->br) << 16 | uint32_t(attr->bg) << 8 | attr->bb;
        if (attr->inverse)
            std::swap(foreground, background);
        const Rect box{int(x) * fw, int(y) * fh, int(cells) * fw, fh};
        self.display.fill(box, background);
        if (size)
            self.display.glyph(self.font, text[0], box.x, box.y, self.scale, foreground);
        return 0;
    }
};

class Signals {
    sigset_t old_{};

public:
    File events;
    Signals() : events([&] {
        sigset_t set;
        sigemptyset(&set);
        for (int signal : {SIGTERM, SIGINT, SIGHUP})
            sigaddset(&set, signal);
        require(sigprocmask(SIG_BLOCK, &set, &old_) == 0, "cannot protect VT restoration");
        return signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    }()) {
        require(events.fd >= 0, "cannot receive shutdown signals");
    }
    ~Signals() { sigprocmask(SIG_SETMASK, &old_, nullptr); }
    void restoreInChild() const { sigprocmask(SIG_SETMASK, &old_, nullptr); }
};

struct Queue {
    std::string bytes;

    void append(std::string_view text) {
        if (text.size() <= 8192 - bytes.size())
            bytes.append(text);
    }

    static void reply(tsm_vte*, const char* data, size_t len, void* context) {
        static_cast<Queue*>(context)->append({data, len});
    }
};

int touchFrame(Evdev& source, const Display& display, const Layout& layout, Tap& tap) {
    const auto* xInfo = libevdev_get_abs_info(source.device.get(), ABS_MT_POSITION_X);
    const auto* yInfo = libevdev_get_abs_info(source.device.get(), ABS_MT_POSITION_Y);
    const auto slots = libevdev_get_num_slots(source.device.get());
    int contacts = 0, x = 0, y = 0;
    for (int slot = 0; slot < slots; ++slot) {
        if (libevdev_get_slot_value(source.device.get(), slot, ABS_MT_TRACKING_ID) < 0)
            continue;
        ++contacts;
        x = libevdev_get_slot_value(source.device.get(), slot, ABS_MT_POSITION_X);
        y = libevdev_get_slot_value(source.device.get(), slot, ABS_MT_POSITION_Y);
    }
    if (contacts != 1)
        return tap.update(contacts, -1);
    auto pixel = [](int value, const input_absinfo& axis, int extent) {
        if (value < axis.minimum || value > axis.maximum)
            return -1;
        return int((int64_t(value) - axis.minimum) * extent / (int64_t(axis.maximum) - axis.minimum + 1));
    };
    return tap.update(contacts, layout.hit(pixel(x, *xInfo, display.width()), pixel(y, *yInfo, display.height())));
}

void validateGeometry(const Evdev& source, const Display& display) {
    const auto* x = libevdev_get_abs_info(source.device.get(), ABS_MT_POSITION_X);
    const auto* y = libevdev_get_abs_info(source.device.get(), ABS_MT_POSITION_Y);
    require(x && y && x->maximum > x->minimum && y->maximum > y->minimum, "invalid touchscreen bounds");
    const auto across = (int64_t(x->maximum) - x->minimum + 1) * display.height();
    const auto down = (int64_t(y->maximum) - y->minimum + 1) * display.width();
    require(std::abs(across - down) <= down / 25, "touchscreen orientation differs from the framebuffer");
}

int loop(const Console& console, int number, const Display& display, const Font& font, Layout& layout, Evdev& touch,
         int signalFd, int pty, tsm_screen* terminal, tsm_vte* vte, Screen& screen, Queue& queue) {
    Tap tap;
    touchFrame(touch, display, layout, tap);
    display.showKeyboard(font, layout);
    screen.age = tsm_screen_draw(terminal, Screen::cell, &screen);
    for (;;) {
        pollfd inputs[]{{pty, POLLIN, 0}, {console.fd(), POLLIN, 0}, {touch.input.fd, POLLIN, 0},
                        {signalFd, POLLIN, 0}};
        if (!queue.bytes.empty())
            inputs[0].events |= POLLOUT;
        if (poll(inputs, std::size(inputs), -1) < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        if (inputs[3].revents) {
            signalfd_siginfo signal{};
            return read(signalFd, &signal, sizeof(signal)) == sizeof(signal) ? 0 : 1;
        }
        if (!console.isActive(number))
            return 1;
        char buffer[8192];
        if (inputs[0].revents & POLLIN) {
            const auto count = read(pty, buffer, sizeof(buffer));
            if (count > 0) {
                tsm_vte_input(vte, buffer, static_cast<size_t>(count));
                screen.age = tsm_screen_draw(terminal, Screen::cell, &screen);
            }
        }
        if (inputs[0].revents & (POLLERR | POLLHUP | POLLNVAL))
            return 0;
        if (inputs[1].revents & POLLIN) {
            const auto count = read(console.fd(), buffer, 256);
            if (count > 0)
                queue.append({buffer, static_cast<size_t>(count)});
        }
        if (inputs[2].revents & POLLIN) {
            input_event event{};
            for (unsigned i = 0; i < 128; ++i) {
                int rc = libevdev_next_event(touch.device.get(), LIBEVDEV_READ_FLAG_NORMAL, &event);
                if (rc == LIBEVDEV_READ_STATUS_SYNC) {
                    tap.reset();
                    for (unsigned j = 0; j < 128; ++j)
                        if (libevdev_next_event(touch.device.get(), LIBEVDEV_READ_FLAG_SYNC, &event) < 0)
                            break;
                    continue;
                }
                if (rc < 0)
                    break;
                if (event.type == EV_SYN && event.code == SYN_REPORT) {
                    if (const int key = touchFrame(touch, display, layout, tap); key >= 0) {
                        queue.append(layout.press(key, tsm_vte_get_flags(vte) & TSM_VTE_FLAG_CURSOR_KEY_MODE));
                        display.showKeyboard(font, layout);
                    }
                }
            }
        }
        if (inputs[2].revents & (POLLHUP | POLLERR | POLLNVAL))
            return 1;
        if (inputs[0].revents & POLLOUT) {
            const auto count = write(pty, queue.bytes.data(), queue.bytes.size());
            if (count > 0)
                queue.bytes.erase(0, static_cast<size_t>(count));
        }
    }
}

int run(const char* option) {
    require(geteuid() == 0 && access("/etc/initrd-release", R_OK) == 0, "the initramfs console is required");
    auto touch = touchscreen();
    for (unsigned attempt = 0; !touch && attempt < 16; ++attempt) {
        usleep(250000);
        touch = touchscreen();
    }
    require(bool(touch), "native touchscreen is unavailable");
    Signals signals;
    const int number = activeConsole();
    Console console(number);
    Display display(number);
    validateGeometry(*touch, display);
    const Font font(console.fd());
    Layout layout(display.width(), display.height());
    const unsigned scale = display.width() / font.width >= 180 ? 2 : 1;
    Screen screen{display, font, scale};
    const auto cols = display.width() / int(font.width * scale);
    const auto rows = layout.top() / int(font.height * scale);
    require(cols >= 40 && rows >= 8, "console area is too small");
    Queue queue;
    queue.bytes.reserve(8192);
    tsm_screen* s = nullptr;
    require(tsm_screen_new(&s, nullptr, nullptr) == 0, "cannot allocate terminal screen");
    std::unique_ptr<tsm_screen, decltype(&tsm_screen_unref)> terminal(s, tsm_screen_unref);
    require(tsm_screen_resize(s, cols, rows) == 0, "cannot size the terminal");
    tsm_vte* vte = nullptr;
    require(tsm_vte_new(&vte, s, Queue::reply, &queue, nullptr, nullptr) == 0, "cannot initialize terminal emulation");
    std::unique_ptr<tsm_vte, decltype(&tsm_vte_unref)> emulator(vte, tsm_vte_unref);
    require(activeConsole() == number, "active console changed during setup");
    console.activate();
    int master = -1;
    winsize size{static_cast<unsigned short>(rows), static_cast<unsigned short>(cols), 0, 0};
    const auto child = forkpty(&master, nullptr, &console.original, &size);
    require(child >= 0, "cannot open a recovery PTY");
    if (child == 0) {
        signals.restoreInChild();
        const auto* tty = ttyname(STDIN_FILENO);
        if (!tty || setenv("CONSOLE", tty, 1) < 0 || setenv("TERM", "xterm", 1) < 0)
            _exit(127);
        execl(sulogin, sulogin, option, nullptr);
        _exit(127);
    }
    int result = 1;
    {
        File pty(master);
        if (fcntl(pty.fd, F_SETFL, O_NONBLOCK) == 0) {
            display.fill({0, 0, display.width(), display.height()}, dark);
            result = loop(console, number, display, font, layout, *touch, signals.events.fd, pty.fd, s, vte, screen, queue);
        }
    }
    int status = 0;
    const auto exited = waitpid(child, &status, WNOHANG);
    if (exited == 0)
        kill(child, SIGTERM);
    if (exited == child && WIFEXITED(status) && WEXITSTATUS(status) == 127)
        return 1;
    return result;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "-e"))
        return 2;
    const char* option = argc == 2 ? argv[1] : nullptr;
    try {
        if (run(option) == 0)
            return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Uke recovery terminal: %s\n", error.what());
    }
    execl(sulogin, sulogin, option, nullptr);
    return 1;
}
