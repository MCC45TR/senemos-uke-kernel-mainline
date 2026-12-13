// SPDX-License-Identifier: MIT
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr std::size_t half = 4 * 1024 * 1024;
constexpr std::size_t length = 2 * half;
using Clock = std::chrono::steady_clock;

void touch(const volatile unsigned char *pages, std::size_t size, std::size_t page)
{
    for (std::size_t offset = 0; offset < size; offset += page)
        (void)pages[offset];
}

void resident(unsigned char *pages, std::size_t page)
{
    std::vector<unsigned char> state(length / page);
    if (mincore(pages, length, state.data()) != 0) {
        std::perror("mincore");
        return;
    }

    std::size_t hot = 0, cold = 0;
    for (std::size_t i = 0; i < half / page; i++) {
        hot += state[i] & 1;
        cold += state[i + half / page] & 1;
    }
    std::printf("hot=%zu cold=%zu page_bytes=%zu\n", hot, cold, page);
}
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    const auto page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || half % static_cast<std::size_t>(page) != 0)
        return 2;
    const auto fd = open(argv[1], O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        std::perror("open");
        return 1;
    }
    struct stat file {};
    if (fstat(fd, &file) != 0 || !S_ISREG(file.st_mode) || file.st_size != length)
        return 2;

    auto *mapping = mmap(nullptr, length, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (mapping == MAP_FAILED) {
        std::perror("mmap");
        return 1;
    }
    auto *pages = static_cast<unsigned char *>(mapping);
    touch(pages, length, page);
    resident(pages, page);
    auto start = reinterpret_cast<std::uintptr_t>(pages);
    std::printf("pid=%d start=%ju middle=%ju end=%ju\n", getpid(),
                static_cast<std::uintmax_t>(start), static_cast<std::uintmax_t>(start + half),
                static_cast<std::uintmax_t>(start + length));
    std::fflush(stdout);

    const auto deadline = Clock::now() + std::chrono::seconds(12);
    pollfd input{STDIN_FILENO, POLLIN, 0};
    bool completed = false;
    while (Clock::now() < deadline) {
        touch(pages, half, page);
        const auto ready = poll(&input, 1, 15);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            break;
        if (ready > 0) {
            char command = 0;
            completed = read(STDIN_FILENO, &command, 1) == 1 && command == 'r';
            break;
        }
    }
    if (!completed)
        return 3;
    resident(pages, page);
    struct rusage before {}, after {};
    getrusage(RUSAGE_SELF, &before);
    const auto resume = Clock::now();
    touch(pages + half, half, page);
    const auto duration = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - resume);
    getrusage(RUSAGE_SELF, &after);
    std::printf("reaccess_us=%jd major_faults=%ld minor_faults=%ld\n",
                static_cast<std::intmax_t>(duration.count()),
                after.ru_majflt - before.ru_majflt, after.ru_minflt - before.ru_minflt);
    return munmap(mapping, length) == 0 ? 0 : 1;
}
