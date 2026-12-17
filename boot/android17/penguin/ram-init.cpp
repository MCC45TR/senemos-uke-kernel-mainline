// SPDX-License-Identifier: MIT
// Diskless arm64 PID 1. No runtime, module loader, storage or secure sessions.
#include <asm/unistd.h>
#include <linux/reboot.h>
#include <linux/tee.h>
#include <linux/fcntl.h>
#include <linux/sched.h>

static_assert(sizeof(long) == 8 && TEE_IMPL_ID_QTEE == 4);
static_assert(TEE_IOC_VERSION == 0x800ca400);

static long call(long n, long a = 0, long b = 0, long c = 0, long d = 0, long e = 0) {
    register long x8 asm("x8") = n;
    register long x0 asm("x0") = a;
    register long x1 asm("x1") = b;
    register long x2 asm("x2") = c;
    register long x3 asm("x3") = d;
    register long x4 asm("x4") = e;
    asm volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4)
                 : "memory", "cc");
    return x0;
}

static long open_node(const char *name, long flags = O_RDONLY) {
    return call(__NR_openat, AT_FDCWD, long(name), flags | O_NOFOLLOW);
}

static void tick() {
    const long interval[] = {0, 250000000};
    call(__NR_nanosleep, long(interval));
}

template<unsigned N> static void marker(const char (&message)[N]) {
    long fd = open_node("/dev/kmsg", O_WRONLY);
    if (fd >= 0) {
        call(__NR_write, fd, long(message), N - 1);
        call(__NR_close, fd);
    } else {
        call(__NR_write, 1, long(message), N - 1);
    }
}

static bool board() {
    long fd = open_node("/sys/firmware/devicetree/base/compatible");
    if (fd < 0) return false;
    char data[256];
    long size = call(__NR_read, fd, long(data), sizeof data);
    call(__NR_close, fd);
    constexpr char required[] = "xiaomi,uke\0qcom,sm7675";
    if (size < long(sizeof required) || size >= long(sizeof data)) return false;
    for (unsigned i = 0; i < sizeof required; ++i)
        if (data[i] != required[i]) return false;
    return true;
}

enum Result { Good = 0, Foreign, Absent, Unexpected, Failed, Timeout };

// A warm reset can lose the ramoops console. Keep a large, readable result
// on VT1 without writing to storage or opening any input or USB interface.
static void show_result(Result result) {
    long fb = open_node("/sys/class/graphics/fb0/virtual_size");
    if (fb < 0) return;
    call(__NR_close, fb);
    long tty = open_node("/dev/tty1", O_WRONLY | O_NOCTTY | O_NONBLOCK);
    if (tty < 0) return;
    static constexpr const char *names[] = {
        "QTEE_VERSION_OK", "WRONG_BOARD", "NO_TEE", "WRONG_PROVIDER", "FAILED", "TIMEOUT"
    };
    static constexpr unsigned char digits[][5] = {
        {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7},
        {5,5,7,1,1}, {7,4,7,1,7}, {7,4,7,5,7}
    };
    // Save and restore the kernel console cursor. Leave the lower rows
    // available for the original timestamped markers.
    char data[1024];
    unsigned used = 0;
    auto append = [&](const char *s) { while (*s) data[used++] = *s++; };
    append("\0337\033[5;8HSENEMOS RAM TEST  ");
    data[used++] = char('1' + result);
    append("  ");
    append(names[result]);
    for (unsigned row = 0; row < 20; ++row) {
        append("\033[");
        data[used++] = char('0' + (row + 7) / 10);
        data[used++] = char('0' + (row + 7) % 10);
        append(";8H");
        for (unsigned col = 0; col < 24; ++col)
            data[used++] = (digits[result][row / 4] & (4U >> (col / 8))) ? '#' : ' ';
    }
    append("\033[28;8HAUTOMATIC RESTART\0338");
    for (int i = 0; i < 3; ++i) {
        if (call(__NR_write, tty, long(data), used) != long(used)) break;
        for (int delay = 0; delay < 20; ++delay) tick();
    }
    call(__NR_close, tty);
}

static Result probe() {
    if (!board()) return Foreign;
    for (int i = 0; i < 24; ++i) {
        long fd = open_node("/dev/tee0");
        if (fd == -2) { tick(); continue; }
        if (fd < 0) return Failed;
        tee_ioctl_version_data version;
        long rc = call(__NR_ioctl, fd, TEE_IOC_VERSION, long(&version));
        call(__NR_close, fd);
        if (rc) return Failed;
        if (version.impl_id != TEE_IMPL_ID_QTEE ||
            !(version.gen_caps & TEE_GEN_CAP_OBJREF) ||
            (version.gen_caps & TEE_GEN_CAP_PRIVILEGED)) return Unexpected;
        return Good;
    }
    return Absent;
}

static Result supervise() {
    if (call(__NR_getpid) != 1 ||
        call(__NR_mount, long("devtmpfs"), long("/dev"), long("devtmpfs"), 0) ||
        call(__NR_mount, long("sysfs"), long("/sys"), long("sysfs"), 1))
        return Failed;
    marker("<3>UKE_RAM_" RAM_TAG " START\n");
    // The child may block in a driver. PID 1 retains the restart deadline.
    long child = call(__NR_clone, 17); // SIGCHLD, separate address space
    if (child == 0) {
        call(__NR_exit, probe());
        __builtin_unreachable();
    }
    if (child < 0) return Failed;
    for (int i = 0; i < 48; ++i) {
        int status = 0;
        long pid = call(__NR_wait4, child, long(&status), 1); // WNOHANG
        if (pid == child && !(status & 255) && (status >> 8) <= Failed)
            return Result(status >> 8);
        if (pid) return Failed;
        tick();
    }
    return Timeout;
}

extern "C" [[noreturn]] void _start() {
    const auto result = supervise();
    switch (result) {
    case Good: marker("<3>UKE_RAM_" RAM_TAG " QTEE_VERSION_OK\n"); break;
    case Foreign: marker("<3>UKE_RAM_" RAM_TAG " WRONG_BOARD\n"); break;
    case Absent: marker("<3>UKE_RAM_" RAM_TAG " NO_TEE\n"); break;
    case Unexpected: marker("<3>UKE_RAM_" RAM_TAG " WRONG_PROVIDER\n"); break;
    case Timeout: marker("<3>UKE_RAM_" RAM_TAG " TIMEOUT\n"); break;
    case Failed: marker("<3>UKE_RAM_" RAM_TAG " FAILED\n"); break;
    }
    show_result(result);
    marker("<3>UKE_RAM_" RAM_TAG " RESTART\n");
    for (int i = 0; i < 12; ++i) tick();
    call(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART);
    call(__NR_exit, 1); // PID 1 exit triggers panic=10 if restart returned.
    __builtin_unreachable();
}
