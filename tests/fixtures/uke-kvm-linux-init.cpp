// SPDX-License-Identifier: MIT
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sched.h>
#include <sys/reboot.h>
#include <time.h>
#include <unistd.h>

[[noreturn]] static void finish(const char *failure, int cpus)
{
    if (failure) {
        std::printf("UKE_KVM_LINUX_FAIL stage=%s\n", failure);
    } else {
        std::printf("UKE_KVM_LINUX_PASS cpus=%d timer=pass migration=pass\n", cpus);
    }
    std::fflush(stdout);
    reboot(RB_POWER_OFF);
    std::puts("UKE_KVM_LINUX_FAIL stage=poweroff");
    std::fflush(stdout);
    for (;;)
        pause();
}

static bool run_on_cpu(int cpu)
{
    cpu_set_t target;
    CPU_ZERO(&target);
    CPU_SET(cpu, &target);
    return sched_setaffinity(0, sizeof(target), &target) == 0 && sched_getcpu() == cpu;
}

static bool wait_for_timer()
{
    constexpr long nanoseconds_per_second = 1000000000L;
    constexpr long interval = 20000000L;
    const timespec wait{0, interval};
    timespec before{}, after{};
    if (clock_gettime(CLOCK_MONOTONIC, &before) || nanosleep(&wait, nullptr) ||
        clock_gettime(CLOCK_MONOTONIC, &after))
        return false;

    const auto elapsed = static_cast<std::int64_t>(after.tv_sec - before.tv_sec) *
        nanoseconds_per_second + after.tv_nsec - before.tv_nsec;
    return elapsed >= interval;
}

static bool exercise_ram_io()
{
    int channel[2];
    if (pipe(channel))
        return false;

    constexpr char sent[] = "uke-aarch64-kvm-guest-memory";
    char received[sizeof(sent)];
    const auto size = static_cast<ssize_t>(sizeof(sent));
    const bool passed = write(channel[1], sent, sizeof(sent)) == size &&
        read(channel[0], received, sizeof(received)) == size &&
        std::memcmp(sent, received, sizeof(sent)) == 0;
    close(channel[0]);
    close(channel[1]);
    return passed;
}

int main(int argc, char **argv)
{
    if (getpid() != 1) {
        std::puts("UKE_KVM_LINUX_FAIL stage=not-pid1");
        return 64;
    }
    if (argc != 2 || (std::strcmp(argv[1], "1") && std::strcmp(argv[1], "2")))
        finish("arguments", 0);

    const int cpus = argv[1][0] - '0';
    cpu_set_t available;
    CPU_ZERO(&available);
    if (sched_getaffinity(0, sizeof(available), &available) || CPU_COUNT(&available) != cpus)
        finish("cpu-count", cpus);

    for (int cpu = 0; cpu < cpus; ++cpu) {
        if (!CPU_ISSET(cpu, &available) || !run_on_cpu(cpu))
            finish("cpu-affinity", cpus);
        if (!wait_for_timer())
            finish("timer", cpus);
    }
    if (cpus > 1 && !run_on_cpu(0))
        finish("return-affinity", cpus);
    if (!exercise_ram_io())
        finish("ram-io", cpus);

    finish(nullptr, cpus);
}
