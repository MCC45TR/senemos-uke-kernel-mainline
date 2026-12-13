// SPDX-License-Identifier: MIT
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string_view>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <utility>

namespace {
struct Descriptor {
    int fd;
    ~Descriptor() { if (fd >= 0) close(fd); }
};

unsigned parse(const char *value, unsigned maximum)
{
    unsigned number = 0;
    const char *end = value + std::strlen(value);
    const auto parsed = std::from_chars(value, end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end && number <= maximum ? number : 0;
}

std::int64_t ns(const timespec &time)
{
    return time.tv_sec * INT64_C(1000000000) + time.tv_nsec;
}

bool qos_value(std::int32_t &value)
{
    Descriptor reader{open("/dev/cpu_dma_latency", O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    return reader.fd >= 0 && read(reader.fd, &value, sizeof(value)) == sizeof(value);
}

int qos(unsigned usec)
{
    Descriptor request{open("/dev/cpu_dma_latency", O_RDWR | O_CLOEXEC | O_NOFOLLOW)};
    if (request.fd < 0)
        return 1;
    std::int32_t baseline = 0, active = 0;
    if (!qos_value(baseline))
        return 1;
    if (usec != 0) {
        const auto constraint = static_cast<std::int32_t>(usec);
        if (write(request.fd, &constraint, sizeof(constraint)) != sizeof(constraint))
            return 1;
    }
    if (!qos_value(active))
        return 1;

    std::array<std::int64_t, 160> samples{};
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 1;
    auto expected = ns(now);
    for (auto &sample : samples) {
        expected += 5'000'000;
        const timespec deadline{expected / 1'000'000'000, expected % 1'000'000'000};
        int result = 0;
        do {
            result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, nullptr);
        } while (result == EINTR);
        if (result != 0 || clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return 1;
        sample = (ns(now) - expected) / 1000;
    }
    std::sort(samples.begin(), samples.end());
    close(std::exchange(request.fd, -1));
    std::int32_t restored = 0;
    if (!qos_value(restored))
        return 1;
    std::printf("request_us=%u baseline_us=%d active_us=%d restored_us=%d count=%zu p95_us=%jd\n",
                usec, baseline, active, restored, samples.size(), static_cast<std::intmax_t>(samples[151]));
    return restored == baseline ? 0 : 3;
}

int pressure(const char *path)
{
    if (!std::string_view(path).starts_with("/sys/fs/cgroup/"))
        return 2;
    Descriptor listener{open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    if (listener.fd < 0)
        return 1;
    constexpr char trigger[] = "some 50000 1000000";
    if (write(listener.fd, trigger, sizeof(trigger) - 1) != sizeof(trigger) - 1)
        return 1;
    pollfd sample{listener.fd, POLLPRI, 0};
    const auto events = poll(&sample, 1, 5000);
    if (events <= 0 || (sample.revents & POLLPRI) == 0)
        return events == 0 ? 3 : 1;
    std::puts("pressure_event=some");
    return 0;
}

int allocate(unsigned mib)
{
    auto length = static_cast<std::size_t>(mib) * 1024 * 1024;
    auto page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0)
        return 1;
    auto *mapping = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED)
        return 1;
    auto *pages = static_cast<volatile unsigned char *>(mapping);
    for (std::size_t offset = 0; offset < length; offset += page_size)
        pages[offset] = 1;
    return munmap(mapping, length) == 0 ? 0 : 1;
}
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    if (std::strcmp(argv[1], "qos") == 0) {
        const auto usec = parse(argv[2], 1000);
        return usec != 0 || std::strcmp(argv[2], "0") == 0 ? qos(usec) : 2;
    }
    if (std::strcmp(argv[1], "pressure") == 0)
        return pressure(argv[2]);
    if (std::strcmp(argv[1], "allocate") == 0) {
        const auto mib = parse(argv[2], 192);
        return mib == 0 ? 2 : allocate(mib);
    }
    return 2;
}
