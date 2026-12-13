// SPDX-License-Identifier: MIT
#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include "ashmem-uapi.h"

// Explicit diagnostic only. No init properties, module loading or global purges.
namespace shared_memory {
struct Descriptor {
    const int fd;
    explicit Descriptor(int fd) : fd(fd) {}
    Descriptor(const Descriptor&) = delete;
    ~Descriptor() { if (fd >= 0) close(fd); }
};

struct View {
    const size_t length;
    void* const ptr;
    View(int fd, size_t bytes, int prot)
        : length(bytes), ptr(mmap(nullptr, bytes, prot, MAP_SHARED, fd, 0)) {}
    View(const View&) = delete;
    ~View() { if (ptr != MAP_FAILED) munmap(ptr, length); }
};

inline bool failure(const char* path, const char* step, int error = errno)
{
    std::fprintf(stderr, "shared-memory path=%s step=%s errno=%d result=fail\n", path, step, error);
    return false;
}

inline int size_of(int fd)
{
    int size;
    do {
        size = ioctl(fd, ASHMEM_GET_SIZE, 0UL);
    } while (size < 0 && errno == EINTR);
    return size;
}

// Reproduce the order used by the December vendor libcutils capability probe.
inline bool memfd_support(int page)
{
    Descriptor file(memfd_create("uke-support", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (file.fd < 0)
        return failure("libcutils", "create");
    if (fcntl(file.fd, F_ADD_SEALS, F_SEAL_FUTURE_WRITE) < 0)
        return failure("libcutils", "seal");
    if (ftruncate(file.fd, page) < 0)
        return failure("libcutils", "truncate");
    const int size = size_of(file.fd);
    if (size != page)
        return failure("libcutils", "size", size < 0 ? errno : EPROTO);
    std::printf("shared-memory path=libcutils bytes=%d result=pass\n", size);
    return true;
}

inline int open_ashmem()
{
    FILE* registration = std::fopen("/sys/class/misc/ashmem/dev", "re");
    if (!registration)
        return -1;
    unsigned int maj, min;
    const int fields = std::fscanf(registration, "%u:%u", &maj, &min);
    std::fclose(registration);
    if (fields != 2) {
        errno = ENODEV;
        return -1;
    }
    struct stat node{};
    if (lstat("/dev/ashmem", &node) < 0)
        return -1;
    if (!S_ISCHR(node.st_mode) || node.st_rdev != makedev(maj, min)) {
        errno = ENODEV;
        return -1;
    }
    const int fd = open("/dev/ashmem", O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    struct stat opened{};
    if (fstat(fd, &opened) < 0 || !S_ISCHR(opened.st_mode) ||
        opened.st_rdev != node.st_rdev || opened.st_dev != node.st_dev || opened.st_ino != node.st_ino) {
        close(fd);
        errno = ENODEV;
        return -1;
    }
    return fd;
}

inline bool exercise(bool legacy, int page)
{
    const char* path = legacy ? "ashmem" : "memfd";
    char name[ASHMEM_NAME_LEN] = "uke-shared";
    Descriptor file(legacy ? open_ashmem() : memfd_create(name, MFD_CLOEXEC | MFD_ALLOW_SEALING));
    const int fd = file.fd;
    if (fd < 0)
        return failure(path, "open");
    if (legacy) {
        if (ioctl(fd, ASHMEM_SET_NAME, name) < 0 || ioctl(fd, ASHMEM_SET_SIZE, size_t(page)) < 0)
            return failure(path, "setup");
    } else if (ftruncate(fd, page) < 0 || fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW) < 0) {
        return failure(path, "setup");
    }
    const int size = size_of(fd);
    if (size != page)
        return failure(path, "size", size < 0 ? errno : EPROTO);
    char received[ASHMEM_NAME_LEN]{};
    if (ioctl(fd, ASHMEM_GET_NAME, received) < 0)
        return failure(path, "name");
    if (std::memcmp(name, received, sizeof("uke-shared")) != 0)
        return failure(path, "name", EPROTO);

    View writer(fd, page, PROT_READ | PROT_WRITE);
    if (writer.ptr == MAP_FAILED)
        return failure(path, "writer");
    Descriptor peer(fcntl(fd, F_DUPFD_CLOEXEC, 0));
    if (peer.fd < 0)
        return failure(path, "dup");
    unsigned long first = 0, second = 0;
    if (ioctl(fd, ASHMEM_GET_FILE_ID, &first) < 0 || ioctl(peer.fd, ASHMEM_GET_FILE_ID, &second) < 0)
        return failure(path, "get-id");
    if (!first || first != second)
        return failure(path, "identity", EPROTO);
    if (ioctl(fd, ASHMEM_SET_PROT_MASK, static_cast<unsigned long>(PROT_READ)) < 0)
        return failure(path, "protect");
    const int mask = ioctl(peer.fd, ASHMEM_GET_PROT_MASK, 0UL);
    if (mask < 0 || (mask & (PROT_READ | PROT_WRITE)) != PROT_READ)
        return failure(path, "mask", mask < 0 ? errno : EPROTO);
    if (!legacy) {
        const int seals = fcntl(fd, F_GET_SEALS);
        constexpr int expected = F_SEAL_FUTURE_WRITE | F_SEAL_SHRINK | F_SEAL_GROW;
        if (seals < 0 || (seals & expected) != expected)
            return failure(path, "seals", seals < 0 ? errno : EPROTO);
    }
    const int restore = ioctl(peer.fd, ASHMEM_SET_PROT_MASK, static_cast<unsigned long>(PROT_READ | PROT_WRITE));
    if (restore != -1 || errno != EINVAL)
        return failure(path, "restore", restore < 0 ? errno : EPROTO);
    View rejected(peer.fd, page, PROT_READ | PROT_WRITE);
    if (rejected.ptr != MAP_FAILED || (errno != EPERM && errno != EACCES))
        return failure(path, "remap", rejected.ptr != MAP_FAILED ? EPROTO : errno);
    View reader(peer.fd, page, PROT_READ);
    if (reader.ptr == MAP_FAILED)
        return failure(path, "reader");
    *static_cast<volatile unsigned char*>(writer.ptr) = 0xa5;
    if (*static_cast<const volatile unsigned char*>(reader.ptr) != 0xa5)
        return failure(path, "share", EPROTO);

    // No content assumptions after unpin. Under pressure ashmem may discard this page.
    ashmem_pin range{};
    if (ioctl(fd, ASHMEM_UNPIN, &range) < 0)
        return failure(path, "unpin");
    const int state = ioctl(fd, ASHMEM_GET_PIN_STATUS, &range);
    if (state != (legacy ? ASHMEM_IS_UNPINNED : ASHMEM_IS_PINNED))
        return failure(path, "pin-state", state < 0 ? errno : EPROTO);
    const int pin = ioctl(fd, ASHMEM_PIN, &range);
    if (pin != ASHMEM_NOT_PURGED && !(legacy && pin == ASHMEM_WAS_PURGED))
        return failure(path, "pin", pin < 0 ? errno : EPROTO);
    const int after = ioctl(fd, ASHMEM_GET_PIN_STATUS, &range);
    if (after != ASHMEM_IS_PINNED)
        return failure(path, "repin", after < 0 ? errno : EPROTO);
    std::printf("shared-memory path=%s bytes=%d purged=%d result=pass\n", path, page, pin);
    return true;
}

inline int check()
{
    const long page = sysconf(_SC_PAGESIZE);
    if (page != 4096 && page != 16384 && page != 65536) {
        failure("system", "page", EINVAL);
        return 1;
    }
    const bool client = memfd_support(page);
    const bool shim = exercise(false, page);
    const bool legacy = exercise(true, page);
    return client && shim && legacy ? 0 : 1;
}
}
