// SPDX-License-Identifier: MIT
// Run each Cliffs VIG fixed matrix on a synthetic P010 layer on a dedicated DRM master.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <drm_fourcc.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace {

void check(bool condition, const char *error) {
    if (!condition)
        throw std::runtime_error(error);
}

struct Device {
    int fd;
    ~Device() { if (fd >= 0) close(fd); }
};

struct Mapping {
    void *address;
    size_t size;
    ~Mapping() { if (address != MAP_FAILED) munmap(address, size); }
};

using Property = std::unique_ptr<drmModePropertyRes, decltype(&drmModeFreeProperty)>;

Property find_property(int fd, uint32_t object, uint32_t type, std::string_view name, uint64_t *value = nullptr) {
    const std::unique_ptr<drmModeObjectProperties, decltype(&drmModeFreeObjectProperties)>
        properties(drmModeObjectGetProperties(fd, object, type), drmModeFreeObjectProperties);
    check(bool(properties), "KMS object properties unavailable");
    for (unsigned i = 0; i < properties->count_props; ++i) {
        Property property(drmModeGetProperty(fd, properties->props[i]), drmModeFreeProperty);
        if (property && name == property->name) {
            if (value)
                *value = properties->prop_values[i];
            return property;
        }
    }
    throw std::runtime_error("Missing KMS property " + std::string(name));
}

void add(drmModeAtomicReq *request, uint32_t object, uint32_t property, uint64_t value) {
    check(drmModeAtomicAddProperty(request, object, property, value) >= 0, "Cannot add KMS property");
}

struct PipelineReset {
    int fd;
    uint32_t plane;
    uint32_t property;
    bool active = false;

    bool clear() {
        if (!active)
            return true;
        const std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)>
            request(drmModeAtomicAlloc(), drmModeAtomicFree);
        if (!request || drmModeAtomicAddProperty(request.get(), plane, property, 0) < 0 ||
            drmModeAtomicCommit(fd, request.get(), 0, nullptr) != 0)
            return false;
        active = false;
        return true;
    }

    ~PipelineReset() {
        if (!clear())
            std::cerr << "Could not clear the diagnostic color pipeline before releasing DRM master\n";
    }
};

uint32_t number(std::string_view input) {
    uint32_t value = 0;
    const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
    check(result.ec == std::errc{} && result.ptr == input.data() + input.size() && value != 0,
          "KMS object IDs must be positive integers");
    return value;
}

uint32_t rgb_reference(std::string_view matrix) {
    const bool full = matrix.find("Full") != std::string_view::npos;
    const bool limited = matrix.find("Limited") != std::string_view::npos;
    check(full != limited, "Unknown VIG matrix range");
    double kr, kb;
    if (matrix.find("601") != std::string_view::npos) {
        kr = 0.299;
        kb = 0.114;
    } else if (matrix.find("709") != std::string_view::npos) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        check(matrix.find("2020") != std::string_view::npos, "Unknown VIG matrix coefficients");
        kr = 0.2627;
        kb = 0.0593;
    }

    const auto y = full ? 420.0 / 1023 : (420.0 - 64) / 876;
    const auto u = (340.0 - 512) / (full ? 1023 : 896);
    const auto v = (690.0 - 512) / (full ? 1023 : 896);
    const auto r = y + 2 * (1 - kr) * v;
    const auto b = y + 2 * (1 - kb) * u;
    const auto g = (y - kr * r - kb * b) / (1 - kr - kb);
    const auto quantize = [](double channel) {
        return static_cast<uint32_t>(std::lround(std::clamp(channel, 0.0, 1.0) * 1023));
    };
    return (quantize(r) << 20) | (quantize(g) << 10) | quantize(b);
}

} // namespace

int main(int argc, char **argv) {
    try {
        const bool optical = argc == 6 && std::string_view(argv[5]) == "--optical";
        check(argc == 5 || optical, "Expected DRM node, DSI connector, CRTC and P010 plane");
        std::ifstream identity("/proc/device-tree/compatible");
        std::string board;
        check(bool(std::getline(identity, board, '\0')) && board == "xiaomi,uke", "This test requires Xiaomi Uke");
        const auto connector_id = number(argv[2]);
        const auto crtc_id = number(argv[3]);
        const auto plane_id = number(argv[4]);
        const Device device{open(argv[1], O_RDWR | O_CLOEXEC)};
        const int fd = device.fd;
        check(fd >= 0 && drmIsMaster(fd) == 1, "A dedicated DRM master is required");
        check(drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1) == 0 &&
              drmSetClientCap(fd, DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE, 1) == 0,
              "The atomic color pipeline API is unavailable");

        const std::unique_ptr<drmModeConnector, decltype(&drmModeFreeConnector)>
            connector(drmModeGetConnector(fd, connector_id), drmModeFreeConnector);
        check(connector && connector->connector_type == DRM_MODE_CONNECTOR_DSI &&
              connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0,
              "Expected a connected DSI panel");
        const auto end = connector->modes + connector->count_modes;
        const auto mode = std::find_if(connector->modes, end, [](const drmModeModeInfo &candidate) {
            return candidate.hdisplay == 3200 && candidate.vdisplay == 2136 && candidate.vrefresh == 60;
        });
        check(mode != end, "The fitted 60 Hz DSI mode is unavailable");
        uint64_t previous_pipeline = 0;
        const auto pipeline = find_property(fd, plane_id, DRM_MODE_OBJECT_PLANE, "COLOR_PIPELINE", &previous_pipeline);
        check(previous_pipeline == 0, "The test requires an unassigned color pipeline");
        uint32_t op = 0;
        for (int i = 0; i < pipeline->count_enums; ++i) {
            if (pipeline->enums[i].value != 0) {
                op = pipeline->enums[i].value;
                break;
            }
        }
        check(op != 0, "The requested KMS plane has no color operations");
        const auto matrix = find_property(fd, op, DRM_MODE_OBJECT_COLOROP, "FIXED_MATRIX_TYPE");
        const auto bypass = find_property(fd, op, DRM_MODE_OBJECT_COLOROP, "BYPASS");
        check(matrix->count_enums == 6, "Expected the six Cliffs output matrix selections");

        constexpr uint32_t width = 1600;
        constexpr uint32_t height = 1068;
        constexpr uint32_t luma_rows = 1088;
        drm_mode_create_dumb allocation{};
        allocation.width = 1664;
        allocation.height = luma_rows + luma_rows / 2;
        allocation.bpp = 16;
        check(drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &allocation) == 0 && allocation.pitch % 256 == 0,
              "Allocation did not provide aligned P010 storage");
        const uint32_t handles[4] = {allocation.handle, allocation.handle};
        const uint32_t pitches[4] = {allocation.pitch, allocation.pitch};
        const uint32_t offsets[4] = {0, allocation.pitch * luma_rows};
        uint32_t framebuffer = 0, mode_blob = 0;
        check(drmModeAddFB2(fd, width, height, DRM_FORMAT_P010, handles, pitches, offsets, &framebuffer, 0) == 0,
              "P010 framebuffer registration failed");
        drm_mode_map_dumb mapping{};
        mapping.handle = allocation.handle;
        check(drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mapping) == 0, "P010 mapping offset unavailable");
        const Mapping buffer{mmap(nullptr, allocation.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mapping.offset),
                             allocation.size};
        check(buffer.address != MAP_FAILED, "P010 mapping failed");
        auto *pixels = static_cast<uint16_t *>(buffer.address);
        const auto luma_samples = offsets[1] / sizeof(uint16_t);
        std::fill(pixels, pixels + luma_samples, uint16_t(420 << 6));
        for (size_t i = luma_samples; i + 1 < allocation.size / sizeof(uint16_t); i += 2) {
            pixels[i] = 340 << 6;
            pixels[i + 1] = 690 << 6;
        }
        drm_mode_create_dumb reference{};
        uint32_t reference_fb = 0;
        Mapping reference_buffer{MAP_FAILED, 0};
        if (optical) {
            reference.width = width;
            reference.height = height;
            reference.bpp = 32;
            check(drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &reference) == 0 &&
                  reference.pitch >= width * sizeof(uint32_t), "RGB reference allocation failed");
            const uint32_t rgb_handles[4] = {reference.handle};
            const uint32_t rgb_pitches[4] = {reference.pitch};
            const uint32_t rgb_offsets[4] = {};
            check(drmModeAddFB2(fd, width, height, DRM_FORMAT_XRGB2101010,
                                rgb_handles, rgb_pitches, rgb_offsets, &reference_fb, 0) == 0,
                  "RGB reference framebuffer registration failed");
            drm_mode_map_dumb rgb_mapping{};
            rgb_mapping.handle = reference.handle;
            check(drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &rgb_mapping) == 0, "RGB reference mapping offset unavailable");
            reference_buffer.address = mmap(nullptr, reference.size, PROT_READ | PROT_WRITE,
                                            MAP_SHARED, fd, rgb_mapping.offset);
            reference_buffer.size = reference.size;
            check(reference_buffer.address != MAP_FAILED, "RGB reference mapping failed");
        }
        check(drmModeCreatePropertyBlob(fd, mode, sizeof(*mode), &mode_blob) == 0, "Mode blob creation failed");
        PipelineReset reset{fd, plane_id, pipeline->prop_id};

        const auto program = [&](const drm_mode_property_enum &selection, bool yuv) {
            const std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)>
                request(drmModeAtomicAlloc(), drmModeAtomicFree);
            check(bool(request), "Atomic request allocation failed");
            const auto set = [&](uint32_t object, uint32_t type, std::string_view name, uint64_t value) {
                const auto property = find_property(fd, object, type, name);
                add(request.get(), object, property->prop_id, value);
            };
            set(connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", crtc_id);
            set(crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1);
            set(crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID", mode_blob);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_ID", crtc_id);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "FB_ID", yuv ? framebuffer : reference_fb);
            for (auto name : {"SRC_X", "SRC_Y"})
                set(plane_id, DRM_MODE_OBJECT_PLANE, name, 0);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_W", width << 16);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_H", height << 16);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_X", 800);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_Y", 534);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_W", width);
            set(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_H", height);
            add(request.get(), plane_id, pipeline->prop_id, yuv ? op : 0);
            if (yuv) {
                add(request.get(), op, matrix->prop_id, selection.value);
                add(request.get(), op, bypass->prop_id, 0);
            }
            for (auto flags : {DRM_MODE_ATOMIC_ALLOW_MODESET | DRM_MODE_ATOMIC_TEST_ONLY, DRM_MODE_ATOMIC_ALLOW_MODESET}) {
                if (drmModeAtomicCommit(fd, request.get(), flags, nullptr) != 0)
                    throw std::runtime_error(std::string(selection.name) + ": " + std::strerror(errno));
            }
            reset.active = yuv;
        };

        for (int i = 0; i < matrix->count_enums; ++i) {
            const auto &selection = matrix->enums[i];
            if (optical) {
                const auto pixel = rgb_reference(selection.name);
                auto *reference_pixels = static_cast<uint32_t *>(reference_buffer.address);
                std::fill(reference_pixels, reference_pixels + reference.size / sizeof(uint32_t), pixel);
                program(selection, false);
                std::cout << "phase=rgb matrix=" << selection.name << " packed_rgb=" << pixel << std::endl;
                usleep(2000000);
            }
            program(selection, true);
            uint64_t actual = 0, active_pipeline = 0, active_bypass = 0;
            find_property(fd, op, DRM_MODE_OBJECT_COLOROP, "FIXED_MATRIX_TYPE", &actual);
            find_property(fd, op, DRM_MODE_OBJECT_COLOROP, "BYPASS", &active_bypass);
            find_property(fd, plane_id, DRM_MODE_OBJECT_PLANE, "COLOR_PIPELINE", &active_pipeline);
            check(actual == selection.value && active_pipeline == op && !active_bypass,
                  "The active KMS color operation differs from the requested matrix");
            if (optical)
                std::cout << "phase=p010 ";
            std::cout << "plane=" << plane_id << " framebuffer=" << framebuffer << " colorop=" << op
                      << " bypass=0 matrix=" << selection.name << std::endl;
            usleep(optical ? 2000000 : 250000);
        }
        usleep(600000);
        check(reset.clear(), "Could not clear the diagnostic color pipeline");
        uint64_t restored_pipeline = 0;
        find_property(fd, plane_id, DRM_MODE_OBJECT_PLANE, "COLOR_PIPELINE", &restored_pipeline);
        check(restored_pipeline == previous_pipeline, "The previous color pipeline was not restored");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "uke-dpu-vig-matrix: " << error.what() << '\n';
        return 1;
    }
}
