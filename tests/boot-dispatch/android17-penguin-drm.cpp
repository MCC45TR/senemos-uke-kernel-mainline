// SPDX-License-Identifier: MIT
// PC fixture for libdrm's Linux platform enumeration. Only xf86drm.o
// calls these functions. No kernel devices or real sysfs are accessed.
#include <xf86drm.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace {
constexpr int render_fd = 512;
constexpr auto render = "/dev/dri/renderD128";
bool can_read_identity, can_list_minors;
int node(struct stat* st) {
    *st = {};
    st->st_mode = S_IFCHR | 0666;
    st->st_rdev = makedev(226, 128);
    return 0;
}
}

extern "C" int fixture_stat(const char* path, struct stat* st) {
    if (std::string_view(path) == render) return node(st);
    if (std::string_view(path) == "/sys/dev/char/226:128/device/drm")
        return stat("minors", st);
    errno = ENOENT;
    return -1;
}

extern "C" int fixture_fstat(int fd, struct stat* st) {
    if (fd == render_fd) return node(st);
    errno = EBADF;
    return -1;
}

extern "C" DIR* fixture_opendir(const char* path) {
    if (std::string_view(path) == "/dev/dri") return opendir("nodes");
    if (std::string_view(path) == "/sys/dev/char/226:128/device/drm" && can_list_minors)
        return opendir("minors");
    errno = EACCES;
    return nullptr;
}

extern "C" FILE* fixture_fopen(const char* path, const char* mode) {
    if (std::string_view(path) == "/sys/dev/char/226:128/device/uevent" &&
        std::string_view(mode) == "r" && can_read_identity)
        return fopen("identity", "r");
    errno = EACCES;
    return nullptr;
}

extern "C" ssize_t fixture_readlink(const char* path, char* buf, size_t size) {
    constexpr std::string_view bus = "../../../../bus/platform";
    if (std::string_view(path) == "/sys/dev/char/226:128/device/subsystem" && size >= bus.size()) {
        memcpy(buf, bus.data(), bus.size());
        return bus.size();
    }
    errno = ENOENT;
    return -1;
}

void check_platform(bool identity, bool minors) {
    can_read_identity = identity;
    can_list_minors = minors;
    drmDevicePtr devices[3]{};
    const int count = drmGetDevices2(0, devices, 3);
    if (count != (identity ? 1 : 0)) throw std::runtime_error("DRM platform count");
    if (count) {
        const auto* gpu = devices[0];
        if (!gpu || gpu->bustype != DRM_BUS_PLATFORM || gpu->available_nodes != (1 << DRM_NODE_RENDER) ||
            !gpu->nodes[DRM_NODE_RENDER] || !gpu->businfo.platform || !gpu->deviceinfo.platform ||
            !gpu->deviceinfo.platform->compatible || !gpu->deviceinfo.platform->compatible[0] ||
            std::string_view(gpu->nodes[DRM_NODE_RENDER]) != render ||
            std::string_view(gpu->businfo.platform->fullname) != "/soc/qcom,kgsl-3d0@3d00000" ||
            std::string_view(gpu->deviceinfo.platform->compatible[0]) != "qcom,adreno-43030b00")
            throw std::runtime_error("DRM platform identity");
        drmFreeDevices(devices, count);
    }
    char* path = drmGetRenderDeviceNameFromFd(render_fd);
    if (minors ? (!path || std::string_view(path) != render) : path != nullptr)
        throw std::runtime_error("DRM render minor");
    free(path);
}
