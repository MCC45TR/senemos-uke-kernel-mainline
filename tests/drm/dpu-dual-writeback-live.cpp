// SPDX-License-Identifier: MIT
// Exercise two physical CRTC clones in one atomic request on a dedicated DRM master.
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include <drm_fourcc.h>
#include <fcntl.h>
#include <linux/sync_file.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace {
void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Descriptor {
    int fd;
    ~Descriptor() { if (fd >= 0) close(fd); }
};

struct Frame {
    drm_mode_create_dumb allocation{};
    uint32_t id = 0;
    uint8_t *pixels = nullptr;

    void create(int fd, const drmModeModeInfo &mode) {
        allocation.width = mode.hdisplay;
        allocation.height = mode.vdisplay;
        allocation.bpp = 32;
        check(drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &allocation) == 0, "Dumb buffer allocation failed");
        const uint32_t handles[4] = {allocation.handle};
        const uint32_t pitches[4] = {allocation.pitch};
        const uint32_t offsets[4] = {};
        check(drmModeAddFB2(fd, allocation.width, allocation.height, DRM_FORMAT_XRGB8888,
                           handles, pitches, offsets, &id, 0) == 0, "Framebuffer registration failed");
        drm_mode_map_dumb mapping{};
        mapping.handle = allocation.handle;
        check(drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mapping) == 0, "Dumb buffer map offset unavailable");
        const auto result = mmap(nullptr, allocation.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mapping.offset);
        check(result != MAP_FAILED, "Dumb buffer mapping failed");
        pixels = static_cast<uint8_t *>(result);
    }

    uint32_t *row(unsigned y) const {
        return reinterpret_cast<uint32_t *>(pixels + y * allocation.pitch);
    }

    ~Frame() { if (pixels) munmap(pixels, allocation.size); }
};

uint32_t object_property(int fd, uint32_t object, uint32_t type, const char *name, uint64_t *value = nullptr) {
    std::unique_ptr<drmModeObjectProperties, decltype(&drmModeFreeObjectProperties)>
        props(drmModeObjectGetProperties(fd, object, type), drmModeFreeObjectProperties);
    check(bool(props), "KMS object properties unavailable");
    for (unsigned i = 0; i < props->count_props; ++i) {
        std::unique_ptr<drmModePropertyRes, decltype(&drmModeFreeProperty)>
            property(drmModeGetProperty(fd, props->props[i]), drmModeFreeProperty);
        if (property && std::strcmp(property->name, name) == 0) {
            if (value)
                *value = props->prop_values[i];
            return property->prop_id;
        }
    }
    throw std::runtime_error(std::string("Missing KMS property ") + name);
}

void add(int fd, drmModeAtomicReq *request, uint32_t object, uint32_t type, const char *name, uint64_t value) {
    const auto property = object_property(fd, object, type, name);
    check(drmModeAtomicAddProperty(request, object, property, value) >= 0, "Atomic property submission failed");
}

uint32_t number(const char *argument) {
    uint32_t value = 0;
    const std::string_view input(argument);
    const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
    check(result.ec == std::errc{} && result.ptr == input.data() + input.size() && value,
          "Connector and CRTC IDs must be positive integers");
    return value;
}

struct Head {
    uint32_t connector, crtc, writeback;
    uint32_t plane = 0;
    uint32_t blob = 0;
    drmModeModeInfo mode{};
    Frame scanout, capture;
    Descriptor fence{-1};

    Head(uint32_t connector_id, uint32_t crtc_id, uint32_t writeback_id)
        : connector(connector_id), crtc(crtc_id), writeback(writeback_id) {}
};

struct WritebackReset {
    int fd;
    const std::array<Head, 2> &heads;
    bool capturing = false;
    bool presenting = false;

    bool detach() {
        if (!capturing)
            return true;
        try {
            const std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)>
                request(drmModeAtomicAlloc(), drmModeAtomicFree);
            if (!request)
                return false;
            for (const auto &head : heads)
                add(fd, request.get(), head.writeback, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", 0);
            if (drmModeAtomicCommit(fd, request.get(), DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr) != 0)
                return false;
            capturing = false;
            return true;
        } catch (const std::exception &) {
            return false;
        }
    }

    bool stop_scanout() {
        if (!presenting)
            return true;
        try {
            const std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)>
                request(drmModeAtomicAlloc(), drmModeAtomicFree);
            check(bool(request), "Cannot allocate diagnostic shutdown request");
            check(drmIsMaster(fd) == 1, "Diagnostic lost DRM master before shutdown");
            for (const auto &head : heads) {
                uint64_t framebuffer = 0;
                object_property(fd, head.plane, DRM_MODE_OBJECT_PLANE, "FB_ID", &framebuffer);
                check(framebuffer == head.scanout.id, "Diagnostic framebuffer changed before shutdown");
                add(fd, request.get(), head.plane, DRM_MODE_OBJECT_PLANE, "FB_ID", 0);
                add(fd, request.get(), head.plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", 0);
                add(fd, request.get(), head.connector, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", 0);
                add(fd, request.get(), head.crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", 0);
                add(fd, request.get(), head.crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", 0);
            }
            if (drmModeAtomicCommit(fd, request.get(), DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr) != 0)
                throw std::runtime_error(std::string("Diagnostic shutdown commit failed: ") + std::strerror(errno));
            presenting = false;
            return true;
        } catch (const std::exception &error) {
            std::cerr << error.what() << '\n';
            return false;
        }
    }

    ~WritebackReset() {
        if (!detach())
            std::cerr << "Could not detach the diagnostic writeback connectors before releasing DRM master\n";
        if (!stop_scanout())
            std::cerr << "Could not stop the diagnostic scanout before releasing DRM master\n";
    }
};

void verify_scanout_after_detach(int fd, const std::array<Head, 2> &heads) {
    using namespace std::chrono_literals;
    std::array<uint64_t, 2> initial{};
    uint64_t timestamp = 0;
    for (size_t i = 0; i < heads.size(); ++i) {
        const auto &head = heads[i];
        uint64_t framebuffer = 0;
        uint64_t capture_crtc = 0;
        object_property(fd, head.plane, DRM_MODE_OBJECT_PLANE, "FB_ID", &framebuffer);
        object_property(fd, head.writeback, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &capture_crtc);
        check(framebuffer == head.scanout.id && !capture_crtc, "Unexpected scanout or capture routing after detach");
        check(drmCrtcGetSequence(fd, head.crtc, &initial[i], &timestamp) == 0,
              "Vblank sequence unavailable after writeback detach");
    }
    for (size_t i = 0; i < heads.size(); ++i) {
        uint64_t current = initial[i];
        const auto deadline = std::chrono::steady_clock::now() + 500ms;
        while (current == initial[i] && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(20ms);
            check(drmCrtcGetSequence(fd, heads[i].crtc, &current, &timestamp) == 0,
                  "Vblank query failed after writeback detach");
        }
        check(current > initial[i], "Vblank stalled after writeback detach");
        std::cout << "writeback_detached crtc=" << heads[i].crtc
                  << " vblank_advance=" << current - initial[i] << '\n';
    }
}

void prepare(int fd, const drmModeRes &resources, Head &head, bool internal, unsigned refresh,
             uint32_t occupied_plane = 0) {
    using Connector = std::unique_ptr<drmModeConnector, decltype(&drmModeFreeConnector)>;
    const Connector screen(drmModeGetConnector(fd, head.connector), drmModeFreeConnector);
    const Connector capture(drmModeGetConnector(fd, head.writeback), drmModeFreeConnector);
    check(screen && screen->connection == DRM_MODE_CONNECTED &&
          screen->connector_type == (internal ? DRM_MODE_CONNECTOR_DSI : DRM_MODE_CONNECTOR_DisplayPort),
          "Expected an attached DSI or DisplayPort display");
    check(capture && capture->connector_type == DRM_MODE_CONNECTOR_WRITEBACK, "Expected a KMS writeback connector");
    const unsigned width = internal ? 3200 : 1920;
    const unsigned height = internal ? 2136 : 1080;
    check(screen->count_modes > 0, "The connected display has no modes");
    const auto end = screen->modes + screen->count_modes;
    const auto mode = std::find_if(screen->modes, end, [&](const drmModeModeInfo &item) {
        return item.hdisplay == width && item.vdisplay == height && item.vrefresh == refresh;
    });
    check(mode != end, "Expected a native panel mode or DisplayPort FHD60");
    head.mode = *mode;

    const auto found = std::find(resources.crtcs, resources.crtcs + resources.count_crtcs, head.crtc);
    check(found != resources.crtcs + resources.count_crtcs, "Requested CRTC not found");
    const auto index = found - resources.crtcs;
    check(index < 32, "CRTC index out of range");
    const std::unique_ptr<drmModePlaneRes, decltype(&drmModeFreePlaneResources)>
        planes(drmModeGetPlaneResources(fd), drmModeFreePlaneResources);
    check(bool(planes), "KMS plane resources unavailable");
    for (unsigned i = 0; i < planes->count_planes; ++i) {
        const std::unique_ptr<drmModePlane, decltype(&drmModeFreePlane)>
            candidate(drmModeGetPlane(fd, planes->planes[i]), drmModeFreePlane);
        if (!candidate || candidate->plane_id == occupied_plane || !(candidate->possible_crtcs & (1U << index)))
            continue;
        uint64_t type = 0;
        object_property(fd, candidate->plane_id, DRM_MODE_OBJECT_PLANE, "type", &type);
        if (type == DRM_PLANE_TYPE_PRIMARY) {
            head.plane = candidate->plane_id;
            break;
        }
    }
    check(head.plane, "Primary plane unavailable for the requested CRTC");
    check(drmModeCreatePropertyBlob(fd, &head.mode, sizeof(head.mode), &head.blob) == 0, "Mode blob failed");
    head.scanout.create(fd, head.mode);
    head.capture.create(fd, head.mode);
    const std::array<uint32_t, 4> colors = internal
        ? std::array<uint32_t, 4>{0x00286414, 0x00642134, 0x00102864, 0x00504638}
        : std::array<uint32_t, 4>{0x00503016, 0x000f605a, 0x00482969, 0x00213e29};
    for (unsigned y = 0; y < height; ++y) {
        auto *line = head.scanout.row(y);
        const unsigned half = y < height / 2 ? 0 : 2;
        std::fill(line, line + width / 2, colors[half]);
        std::fill(line + width / 2, line + width, colors[half + 1]);
    }
    std::memset(head.capture.pixels, 0x19, head.capture.allocation.size);
}

void configure(int fd, drmModeAtomicReq *request, Head &head, bool test) {
    add(fd, request, head.connector, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", head.crtc);
    add(fd, request, head.writeback, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", head.crtc);
    add(fd, request, head.crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", head.blob);
    add(fd, request, head.crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", head.crtc);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "FB_ID", head.scanout.id);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "COLOR_PIPELINE", 0);
    for (const auto *name : {"CRTC_X", "CRTC_Y", "SRC_X", "SRC_Y"})
        add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, name, 0);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "CRTC_W", head.mode.hdisplay);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "CRTC_H", head.mode.vdisplay);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "SRC_W", uint32_t(head.mode.hdisplay) << 16);
    add(fd, request, head.plane, DRM_MODE_OBJECT_PLANE, "SRC_H", uint32_t(head.mode.vdisplay) << 16);
    add(fd, request, head.writeback, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_FB_ID", head.capture.id);
    if (!test)
        add(fd, request, head.writeback, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_OUT_FENCE_PTR",
            reinterpret_cast<uintptr_t>(&head.fence.fd));
}

bool fence_signalled(const Head &head) {
    pollfd fence{head.fence.fd, POLLIN, 0};
    if (fence.fd < 0 || poll(&fence, 1, 2000) != 1 || !(fence.revents & POLLIN))
        return false;
    sync_file_info status{};
    return ioctl(fence.fd, SYNC_IOC_FILE_INFO, &status) == 0 && status.status > 0;
}

bool verify_pixels(const Head &head) {
    std::array<size_t, 4> differing{};
    size_t untouched = 0;
    for (unsigned y = 0; y < head.mode.vdisplay; ++y) {
        const auto *want = head.scanout.row(y), *got = head.capture.row(y);
        for (unsigned x = 0; x < head.mode.hdisplay; ++x) {
            const auto quadrant = (y >= head.mode.vdisplay / 2 ? 2 : 0) +
                                  (x >= head.mode.hdisplay / 2 ? 1 : 0);
            differing[quadrant] += ((want[x] ^ got[x]) & 0x00ffffff) != 0;
            untouched += (got[x] & 0x00ffffff) == 0x00191919;
        }
    }
    std::cout << "writeback=" << head.writeback << " connector=" << head.connector << " crtc=" << head.crtc
              << " size=" << head.mode.hdisplay << 'x' << head.mode.vdisplay
              << " fence=signalled differing_rgb_quadrants=" << differing[0] << ',' << differing[1]
              << ',' << differing[2] << ',' << differing[3] << " untouched=" << untouched << '\n';
    for (int y : {head.mode.vdisplay / 4, 3 * head.mode.vdisplay / 4}) {
        for (int x : {head.mode.hdisplay / 4, 3 * head.mode.hdisplay / 4}) {
            std::cout << "  sample=" << x << ',' << y << " expected=" << std::hex
                      << (head.scanout.row(y)[x] & 0x00ffffff) << " actual="
                      << (head.capture.row(y)[x] & 0x00ffffff) << std::dec << '\n';
        }
    }
    return std::all_of(differing.begin(), differing.end(), [](size_t count) { return count == 0; });
}
} // namespace

int main(int argc, char **argv) {
    try {
        check(argc == 8, "Expected DRM node, DSI CRTC WB, DP CRTC WB");
        std::ifstream identity("/proc/device-tree/compatible");
        std::string board;
        check(bool(std::getline(identity, board, '\0')) && board == "xiaomi,uke", "This diagnostic requires Xiaomi Uke");
        std::array<Head, 2> heads{{{number(argv[2]), number(argv[3]), number(argv[4])},
                                   {number(argv[5]), number(argv[6]), number(argv[7])}}};
        check(heads[0].crtc != heads[1].crtc && heads[0].writeback != heads[1].writeback,
              "The two captures require independent CRTCs and writeback connectors");
        const Descriptor drm{open(argv[1], O_RDWR | O_CLOEXEC)};
        check(drm.fd >= 0 && drmIsMaster(drm.fd) == 1, "A dedicated DRM master is required");
        check(drmSetClientCap(drm.fd, DRM_CLIENT_CAP_ATOMIC, 1) == 0 &&
              drmSetClientCap(drm.fd, DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE, 1) == 0 &&
              drmSetClientCap(drm.fd, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1) == 0, "Atomic writeback unavailable");
        const std::unique_ptr<drmModeRes, decltype(&drmModeFreeResources)>
            resources(drmModeGetResources(drm.fd), drmModeFreeResources);
        check(bool(resources), "KMS resources unavailable");
        prepare(drm.fd, *resources, heads[0], true, 60);
        prepare(drm.fd, *resources, heads[1], false, 60, heads[0].plane);
        WritebackReset reset{drm.fd, heads};

        for (bool test : {true, false}) {
            const std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)>
                request(drmModeAtomicAlloc(), drmModeAtomicFree);
            check(bool(request), "Atomic request allocation failed");
            for (auto &head : heads)
                configure(drm.fd, request.get(), head, test);
            const uint32_t flags = DRM_MODE_ATOMIC_ALLOW_MODESET | (test ? DRM_MODE_ATOMIC_TEST_ONLY : 0);
            const int result = drmModeAtomicCommit(drm.fd, request.get(), flags, nullptr);
            if (result)
                throw std::runtime_error(std::string(test ? "Dual writeback test-only failed: " : "Dual writeback commit failed: ") + std::strerror(errno));
            if (!test) {
                reset.capturing = true;
                reset.presenting = true;
            }
        }
        check(heads[0].fence.fd != heads[1].fence.fd, "The captures did not return independent fences");
        const bool first = fence_signalled(heads[0]);
        const bool second = fence_signalled(heads[1]);
        check(first && second, "Both writeback fences must complete successfully");
        const bool first_pixels = verify_pixels(heads[0]);
        const bool second_pixels = verify_pixels(heads[1]);
        check(reset.detach(), "Could not detach both diagnostic writeback connectors");
        verify_scanout_after_detach(drm.fd, heads);
        check(reset.stop_scanout(), "Could not stop diagnostic scanout before closing its framebuffers");
        std::cout << "CWB_TEST_SCANOUT_STOPPED\n";
        check(first_pixels && second_pixels, "Captured pixels differ from the expected scanout pattern");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "uke-dpu-dual-writeback: " << error.what() << '\n';
        return 1;
    }
}
