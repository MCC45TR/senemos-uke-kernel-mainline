// SPDX-License-Identifier: MIT
#include "color-management-v1.h"
#include "color-representation-v1.h"
#include "linux-dmabuf-v1.h"
#include "presentation-time.h"
#include "viewporter.h"
#include "xdg-shell.h"

#include <drm_fourcc.h>
#include <gst/allocators/gstdmabuf.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video-hdr.h>
#include <gst/video/video.h>
#include <gst/video/video-info-dma.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <list>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template <typename T>
T *bind(wl_registry *registry, uint32_t name, const wl_interface &interface, uint32_t version)
{
    return static_cast<T *>(wl_registry_bind(registry, name, &interface, version));
}

struct Output {
    wl_output *object;
    std::string name;
};

struct Frame {
    wl_buffer *object;
    GstBuffer *storage;
    bool released = false;

    Frame(wl_buffer *buffer, GstBuffer *source) : object(buffer), storage(gst_buffer_ref(source)) {}
    ~Frame()
    {
        if (object)
            wl_buffer_destroy(object);
        gst_buffer_unref(storage);
    }
};

struct DmabufFeedback {
    struct Entry {
        uint32_t format;
        uint32_t padding;
        uint64_t modifier;
    };
    static_assert(sizeof(Entry) == 16);

    std::vector<Entry> table;
    uint32_t trancheFlags = 0;
    bool trancheP010 = false;
    unsigned pendingScanout = 0;
    bool pendingP010 = false;
    unsigned updates = 0;
    unsigned peakScanoutTranches = 0;
    bool advertisedLinearP010 = false;
    bool invalid = false;
};

const zwp_linux_dmabuf_feedback_v1_listener dmabufFeedbackListener {
    .done = [](void *data, zwp_linux_dmabuf_feedback_v1 *) {
        auto &feedback = *static_cast<DmabufFeedback *>(data);
        ++feedback.updates;
        feedback.peakScanoutTranches = std::max(feedback.peakScanoutTranches, feedback.pendingScanout);
        feedback.advertisedLinearP010 |= feedback.pendingP010;
        feedback.pendingScanout = 0;
        feedback.pendingP010 = false;
    },
    .format_table = [](void *data, zwp_linux_dmabuf_feedback_v1 *, int32_t fd, uint32_t size) {
        auto &feedback = *static_cast<DmabufFeedback *>(data);
        using Entry = DmabufFeedback::Entry;
        constexpr uint32_t maximum = (1U << 16) * sizeof(Entry);
        struct stat file{};
        if (size == 0 || size % sizeof(Entry) || size > maximum ||
            fstat(fd, &file) != 0 || file.st_size < size) {
            close(fd);
            feedback.invalid = true;
            return;
        }
        void *mapping = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (mapping == MAP_FAILED) {
            feedback.invalid = true;
            return;
        }
        feedback.table.resize(size / sizeof(Entry));
        std::memcpy(feedback.table.data(), mapping, size);
        munmap(mapping, size);
    },
    .main_device = [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
    .tranche_done = [](void *data, zwp_linux_dmabuf_feedback_v1 *) {
        auto &feedback = *static_cast<DmabufFeedback *>(data);
        if (feedback.trancheFlags & ZWP_LINUX_DMABUF_FEEDBACK_V1_TRANCHE_FLAGS_SCANOUT) {
            ++feedback.pendingScanout;
            feedback.pendingP010 |= feedback.trancheP010;
        }
        feedback.trancheFlags = 0;
        feedback.trancheP010 = false;
    },
    .tranche_target_device = [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
    .tranche_formats = [](void *data, zwp_linux_dmabuf_feedback_v1 *, wl_array *indices) {
        auto &feedback = *static_cast<DmabufFeedback *>(data);
        if (indices->size % sizeof(uint16_t)) {
            feedback.invalid = true;
            return;
        }
        const auto *bytes = static_cast<const char *>(indices->data);
        for (size_t offset = 0; offset < indices->size; offset += sizeof(uint16_t)) {
            uint16_t index;
            std::memcpy(&index, bytes + offset, sizeof(index));
            if (index >= feedback.table.size()) {
                feedback.invalid = true;
                return;
            }
            const auto &entry = feedback.table[index];
            feedback.trancheP010 |= entry.format == DRM_FORMAT_P010 && entry.modifier == DRM_FORMAT_MOD_LINEAR;
        }
    },
    .tranche_flags = [](void *data, zwp_linux_dmabuf_feedback_v1 *, uint32_t flags) {
        static_cast<DmabufFeedback *>(data)->trancheFlags = flags;
    },
};

struct Client {
    wl_display *display = nullptr;
    wl_compositor *compositor = nullptr;
    xdg_wm_base *shell = nullptr;
    wp_viewporter *viewporter = nullptr;
    zwp_linux_dmabuf_v1 *dmabuf = nullptr;
    wp_presentation *presenter = nullptr;
    wp_color_manager_v1 *colors = nullptr;
    wp_color_representation_manager_v1 *representations = nullptr;
    wl_surface *surface = nullptr;
    wp_viewport *viewport = nullptr;
    wp_image_description_v1 *description = nullptr;
    std::list<Output> outputs;
    std::list<Frame> frames;
    DmabufFeedback dmabufFeedback;

    int32_t configuredWidth = 0;
    int32_t configuredHeight = 0;
    bool configured = false;
    bool closeRequested = false;
    bool descriptionReady = false;
    bool descriptionFailed = false;
    bool masteringSupported = false;
    unsigned submitted = 0;
    unsigned presented = 0;
    unsigned zeroCopy = 0;
    unsigned discarded = 0;
    unsigned pending = 0;
    uint64_t firstPresentation = 0;
    uint64_t lastPresentation = 0;

    ~Client()
    {
        // Disconnect before releasing any DMA-BUF the compositor still owns.
        if (display)
            wl_display_disconnect(display);
        for (auto &frame : frames)
            frame.object = nullptr;
    }

    void dispatch(int milliseconds)
    {
        while (wl_display_prepare_read(display) != 0)
            require(wl_display_dispatch_pending(display) >= 0, "Wayland dispatch failed");
        const bool writable = wl_display_flush(display) >= 0;
        if (!writable && errno != EAGAIN) {
            wl_display_cancel_read(display);
            throw std::runtime_error("Wayland flush failed");
        }

        pollfd fd{wl_display_get_fd(display), static_cast<short>(POLLIN | (writable ? 0 : POLLOUT)), 0};
        const int result = poll(&fd, 1, milliseconds);
        if (result > 0 && (fd.revents & POLLIN)) {
            require(wl_display_read_events(display) >= 0, "Wayland event read failed");
        } else {
            const int saved = errno;
            wl_display_cancel_read(display);
            require(result >= 0 || saved == EINTR, "Wayland poll failed");
        }
        require((fd.revents & (POLLERR | POLLHUP | POLLNVAL)) == 0, "Wayland connection closed");
        require(wl_display_dispatch_pending(display) >= 0, "Wayland dispatch failed");
        frames.remove_if([](const Frame &frame) { return frame.released; });
    }
};

const wl_output_listener outputListener {
    .geometry = [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *, const char *, int32_t) {},
    .mode = [](void *, wl_output *, uint32_t, int32_t, int32_t, int32_t) {},
    .done = [](void *, wl_output *) {},
    .scale = [](void *, wl_output *, int32_t) {},
    .name = [](void *data, wl_output *, const char *name) { static_cast<Output *>(data)->name = name; },
    .description = [](void *, wl_output *, const char *) {},
};

void registerGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    auto &client = *static_cast<Client *>(data);
    if (!std::strcmp(interface, wl_compositor_interface.name) && version >= 4) {
        client.compositor = bind<wl_compositor>(registry, name, wl_compositor_interface, 4);
    } else if (!std::strcmp(interface, xdg_wm_base_interface.name)) {
        client.shell = bind<xdg_wm_base>(registry, name, xdg_wm_base_interface, 1);
    } else if (!std::strcmp(interface, wp_viewporter_interface.name)) {
        client.viewporter = bind<wp_viewporter>(registry, name, wp_viewporter_interface, 1);
    } else if (!std::strcmp(interface, zwp_linux_dmabuf_v1_interface.name) && version >= 3) {
        client.dmabuf = bind<zwp_linux_dmabuf_v1>(registry, name, zwp_linux_dmabuf_v1_interface, 4 <= version ? 4 : 3);
    } else if (!std::strcmp(interface, wp_presentation_interface.name)) {
        client.presenter = bind<wp_presentation>(registry, name, wp_presentation_interface, 1);
    } else if (!std::strcmp(interface, wp_color_manager_v1_interface.name)) {
        client.colors = bind<wp_color_manager_v1>(registry, name, wp_color_manager_v1_interface, 1);
        static const auto listener = [] {
            wp_color_manager_v1_listener value{};
            value.supported_feature = [](void *data, wp_color_manager_v1 *, uint32_t feature) {
                if (feature == WP_COLOR_MANAGER_V1_FEATURE_SET_MASTERING_DISPLAY_PRIMARIES)
                    static_cast<Client *>(data)->masteringSupported = true;
            };
            value.supported_intent = [](void *, wp_color_manager_v1 *, uint32_t) {};
            value.supported_tf_named = [](void *, wp_color_manager_v1 *, uint32_t) {};
            value.supported_primaries_named = [](void *, wp_color_manager_v1 *, uint32_t) {};
            value.done = [](void *, wp_color_manager_v1 *) {};
            return value;
        }();
        wp_color_manager_v1_add_listener(client.colors, &listener, &client);
    } else if (!std::strcmp(interface, wp_color_representation_manager_v1_interface.name)) {
        client.representations = bind<wp_color_representation_manager_v1>(registry, name, wp_color_representation_manager_v1_interface, 1);
    } else if (!std::strcmp(interface, wl_output_interface.name) && version >= 4) {
        auto &output = client.outputs.emplace_back(Output{bind<wl_output>(registry, name, wl_output_interface, 4), {}});
        wl_output_add_listener(output.object, &outputListener, &output);
    }
}

void openWindow(Client &client, const std::string &output, bool fullscreen)
{
    client.display = wl_display_connect(nullptr);
    require(client.display, "Cannot connect to Wayland");
    auto *registry = wl_display_get_registry(client.display);
    static const wl_registry_listener registryListener{registerGlobal, [](void *, wl_registry *, uint32_t) {}};
    wl_registry_add_listener(registry, &registryListener, &client);
    require(wl_display_roundtrip(client.display) >= 0 && wl_display_roundtrip(client.display) >= 0, "Cannot enumerate Wayland globals");
    require(client.compositor && client.shell && client.viewporter && client.dmabuf &&
            client.presenter && client.colors && client.representations, "Required Wayland protocol unavailable");

    static const xdg_wm_base_listener shellListener{[](void *, xdg_wm_base *shell, uint32_t serial) {
        xdg_wm_base_pong(shell, serial);
    }};
    xdg_wm_base_add_listener(client.shell, &shellListener, nullptr);

    client.surface = wl_compositor_create_surface(client.compositor);
    if (zwp_linux_dmabuf_v1_get_version(client.dmabuf) >=
        ZWP_LINUX_DMABUF_V1_GET_SURFACE_FEEDBACK_SINCE_VERSION) {
        auto *feedback = zwp_linux_dmabuf_v1_get_surface_feedback(client.dmabuf, client.surface);
        require(feedback, "Could not request surface DMA-BUF feedback");
        zwp_linux_dmabuf_feedback_v1_add_listener(feedback, &dmabufFeedbackListener, &client.dmabufFeedback);
    }
    client.viewport = wp_viewporter_get_viewport(client.viewporter, client.surface);
    auto *base = xdg_wm_base_get_xdg_surface(client.shell, client.surface);
    static const xdg_surface_listener baseListener{[](void *data, xdg_surface *base, uint32_t serial) {
        xdg_surface_ack_configure(base, serial);
        static_cast<Client *>(data)->configured = true;
    }};
    xdg_surface_add_listener(base, &baseListener, &client);
    auto *window = xdg_surface_get_toplevel(base);
    static const auto windowListener = [] {
        xdg_toplevel_listener value{};
        value.configure = [](void *data, xdg_toplevel *, int32_t width, int32_t height, wl_array *) {
            auto &client = *static_cast<Client *>(data);
            client.configuredWidth = width;
            client.configuredHeight = height;
        };
        value.close = [](void *data, xdg_toplevel *) { static_cast<Client *>(data)->closeRequested = true; };
        return value;
    }();
    xdg_toplevel_add_listener(window, &windowListener, &client);
    xdg_toplevel_set_title(window, "Uke Iris scanout check");
    xdg_toplevel_set_app_id(window, "org.uke.IrisScanoutCheck");
    if (fullscreen) {
        auto destination = std::find_if(client.outputs.begin(), client.outputs.end(), [&](const Output &candidate) {
            return candidate.name == output;
        });
        require(destination != client.outputs.end(), "Requested Wayland output unavailable");
        xdg_toplevel_set_fullscreen(window, destination->object);
    }
    wl_surface_commit(client.surface);
    for (auto deadline = Clock::now() + 3s; !client.configured && Clock::now() < deadline;)
        client.dispatch(40);
    require(client.configured && !client.closeRequested, "Wayland did not configure the window");
}

uint32_t coefficients(GstVideoColorMatrix matrix)
{
    switch (matrix) {
    case GST_VIDEO_COLOR_MATRIX_BT601:
        return WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT601;
    case GST_VIDEO_COLOR_MATRIX_BT709:
        return WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709;
    case GST_VIDEO_COLOR_MATRIX_BT2020:
        return WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT2020;
    default:
        throw std::runtime_error("Unsupported video matrix");
    }
}

struct HdrMetadata {
    GstVideoMasteringDisplayInfo mastering{};
    GstVideoContentLightLevel light{};
};

HdrMetadata hdrMetadata(const GstCaps *decoded, const GstCaps *encoded)
{
    HdrMetadata metadata;
    require((decoded && gst_video_mastering_display_info_from_caps(&metadata.mastering, decoded)) ||
            (encoded && gst_video_mastering_display_info_from_caps(&metadata.mastering, encoded)),
            "PQ mastering display information missing from decoded and parsed caps");
    require((decoded && gst_video_content_light_level_from_caps(&metadata.light, decoded)) ||
            (encoded && gst_video_content_light_level_from_caps(&metadata.light, encoded)),
            "PQ content light level missing from decoded and parsed caps");
    return metadata;
}

void checkHdrCaps()
{
    using Caps = std::unique_ptr<GstCaps, decltype(&gst_caps_unref)>;
    const Caps decoded(gst_caps_from_string("video/x-raw, format=P010_10LE"), gst_caps_unref);
    const Caps parsed(gst_caps_from_string(
        "video/x-h265, mastering-display-info=(string)35400:14600:8500:39850:6550:2300:15635:16450:4200000:50, "
        "content-light-level=(string)420:160"), gst_caps_unref);
    require(decoded && parsed, "HDR test caps did not parse");
    const auto [mastering, light] = hdrMetadata(decoded.get(), parsed.get());
    require(mastering.max_display_mastering_luminance == 4200000 &&
            mastering.min_display_mastering_luminance == 50 &&
            light.max_content_light_level == 420 && light.max_frame_average_light_level == 160,
            "HDR metadata did not survive the parsed caps fallback");
    GstVideoContentLightLevel decodedLight{};
    decodedLight.max_content_light_level = 500;
    decodedLight.max_frame_average_light_level = 180;
    require(gst_video_content_light_level_add_to_caps(&decodedLight, decoded.get()), "Cannot set decoded HDR test caps");
    require(hdrMetadata(decoded.get(), parsed.get()).light.max_content_light_level == 500,
            "Parsed HDR light level replaced the negotiated decoded value");
}

void configureColor(Client &client, const GstVideoInfo &info, const GstCaps *caps, GstPad *parserOutput)
{
    const auto color = info.colorimetry;
    const bool pq = color.transfer == GST_VIDEO_TRANSFER_SMPTE2084;
    require(pq || color.transfer == GST_VIDEO_TRANSFER_BT709 || color.transfer == GST_VIDEO_TRANSFER_GAMMA22 ||
            color.transfer == GST_VIDEO_TRANSFER_BT601, "Unsupported video transfer function");
    require(color.primaries == GST_VIDEO_COLOR_PRIMARIES_BT2020 || color.primaries == GST_VIDEO_COLOR_PRIMARIES_BT709,
            "Unsupported video primaries");
    require(color.range == GST_VIDEO_COLOR_RANGE_0_255 || color.range == GST_VIDEO_COLOR_RANGE_16_235,
            "Unsupported video range");

    auto *parameters = wp_color_manager_v1_create_parametric_creator(client.colors);
    const uint32_t tf = pq ? WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ :
        (color.transfer == GST_VIDEO_TRANSFER_GAMMA22 ? WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_GAMMA22 :
         WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_BT1886);
    wp_image_description_creator_params_v1_set_tf_named(parameters, tf);
    wp_image_description_creator_params_v1_set_primaries_named(parameters,
        color.primaries == GST_VIDEO_COLOR_PRIMARIES_BT2020 ? WP_COLOR_MANAGER_V1_PRIMARIES_BT2020 :
        WP_COLOR_MANAGER_V1_PRIMARIES_SRGB);
    if (pq) {
        require(client.masteringSupported, "Compositor does not advertise mastering display parameters");
        const std::unique_ptr<GstCaps, decltype(&gst_caps_unref)> encoded(
            gst_pad_get_current_caps(parserOutput), gst_caps_unref);
        const auto [mastering, light] = hdrMetadata(caps, encoded.get());
        std::printf("pq_metadata max_mastering=%u min_mastering=%u max_cll=%u max_fall=%u\n",
                    mastering.max_display_mastering_luminance, mastering.min_display_mastering_luminance,
                    unsigned(light.max_content_light_level), unsigned(light.max_frame_average_light_level));
        const auto &p = mastering.display_primaries;
        const auto w = mastering.white_point;
        wp_image_description_creator_params_v1_set_mastering_display_primaries(parameters,
            20 * p[0].x, 20 * p[0].y, 20 * p[1].x, 20 * p[1].y, 20 * p[2].x, 20 * p[2].y, 20 * w.x, 20 * w.y);
        wp_image_description_creator_params_v1_set_mastering_luminance(parameters,
            mastering.min_display_mastering_luminance, mastering.max_display_mastering_luminance / 10000);
        if (light.max_content_light_level)
            wp_image_description_creator_params_v1_set_max_cll(parameters, light.max_content_light_level);
        if (light.max_frame_average_light_level)
            wp_image_description_creator_params_v1_set_max_fall(parameters, light.max_frame_average_light_level);
    }
    client.description = wp_image_description_creator_params_v1_create(parameters);
    static const auto descriptionListener = [] {
        wp_image_description_v1_listener value{};
        value.ready = [](void *data, wp_image_description_v1 *, uint32_t) {
            static_cast<Client *>(data)->descriptionReady = true;
        };
        value.failed = [](void *data, wp_image_description_v1 *, uint32_t, const char *message) {
            std::fprintf(stderr, "%s\n", message);
            static_cast<Client *>(data)->descriptionFailed = true;
        };
        return value;
    }();
    wp_image_description_v1_add_listener(client.description, &descriptionListener, &client);
    for (auto deadline = Clock::now() + 3s;
         !client.descriptionReady && !client.descriptionFailed && Clock::now() < deadline;)
        client.dispatch(40);
    require(client.descriptionReady, "Compositor refused the video color description");

    auto *colorSurface = wp_color_manager_v1_get_surface(client.colors, client.surface);
    wp_color_management_surface_v1_set_image_description(colorSurface, client.description,
        WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL);
    auto *representation = wp_color_representation_manager_v1_get_surface(client.representations, client.surface);
    wp_color_representation_surface_v1_set_coefficients_and_range(representation, coefficients(color.matrix),
        color.range == GST_VIDEO_COLOR_RANGE_0_255 ? WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL :
        WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED);
}

const wl_buffer_listener bufferListener{[](void *data, wl_buffer *) { static_cast<Frame *>(data)->released = true; }};

const wp_presentation_feedback_listener feedbackListener {
    .sync_output = [](void *, struct wp_presentation_feedback *, wl_output *) {},
    .presented = [](void *data, struct wp_presentation_feedback *feedback, uint32_t secHigh, uint32_t secLow,
                    uint32_t nanoseconds, uint32_t, uint32_t, uint32_t, uint32_t flags) {
        auto &client = *static_cast<Client *>(data);
        const uint64_t seconds = (uint64_t(secHigh) << 32) | secLow;
        client.lastPresentation = seconds * 1'000'000'000 + nanoseconds;
        if (client.presented == 0)
            client.firstPresentation = client.lastPresentation;
        ++client.presented;
        if (flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY)
            ++client.zeroCopy;
        --client.pending;
        wp_presentation_feedback_destroy(feedback);
    },
    .discarded = [](void *data, struct wp_presentation_feedback *feedback) {
        auto &client = *static_cast<Client *>(data);
        ++client.discarded;
        --client.pending;
        wp_presentation_feedback_destroy(feedback);
    },
};

struct Plane {
    int fd;
    uint32_t offset;
    uint32_t stride;
};

Plane planeLayout(GstBuffer *source, const GstVideoMeta &meta, unsigned plane, unsigned height, unsigned rowBytes)
{
    require(meta.stride[plane] > 0 && static_cast<unsigned>(meta.stride[plane]) >= rowBytes, "Invalid P010 row pitch");
    const uint64_t needed = uint64_t(meta.stride[plane]) * (height - 1) + rowBytes;
    require(needed <= std::numeric_limits<gsize>::max(), "P010 plane size overflow");
    guint index, length;
    gsize skip;
    require(gst_buffer_find_memory(source, meta.offset[plane], needed, &index, &length, &skip) && length == 1,
            "P010 plane is not contiguous in a DMA-BUF");
    GstMemory *memory = gst_buffer_peek_memory(source, index);
    require(gst_is_dmabuf_memory(memory), "Iris output is not DMA-BUF backed");
    gsize offset;
    gst_memory_get_sizes(memory, &offset, nullptr);
    require(offset <= UINT32_MAX && skip <= UINT32_MAX - offset, "P010 plane offset overflow");
    const int fd = gst_dmabuf_memory_get_fd(memory);
    require(fd >= 0, "No Iris DMA-BUF descriptor");
    return {fd, static_cast<uint32_t>(offset + skip), static_cast<uint32_t>(meta.stride[plane])};
}

void submit(Client &client, GstSample *sample, GstVideoInfoDmaDrm &format)
{
    GstBuffer *source = gst_sample_get_buffer(sample);
    const auto *meta = source ? gst_buffer_get_video_meta(source) : nullptr;
    const unsigned width = format.vinfo.width;
    const unsigned height = format.vinfo.height;
    require(width > 0 && width <= 4096 && height > 0 && height <= 4096 && width % 2 == 0 && height % 2 == 0 &&
            meta && meta->n_planes == 2, "Invalid P010 DMA-BUF layout");
    const Plane planes[] {planeLayout(source, *meta, 0, height, 2 * width),
                          planeLayout(source, *meta, 1, height / 2, 2 * width)};
    auto *parameters = zwp_linux_dmabuf_v1_create_params(client.dmabuf);
    for (unsigned plane = 0; plane < 2; ++plane) {
        const auto &layout = planes[plane];
        zwp_linux_buffer_params_v1_add(parameters, layout.fd, plane, layout.offset, layout.stride, 0, 0);
    }
    auto *buffer = zwp_linux_buffer_params_v1_create_immed(parameters, width, height, DRM_FORMAT_P010, 0);
    zwp_linux_buffer_params_v1_destroy(parameters);
    auto &frame = client.frames.emplace_back(buffer, source);
    wl_buffer_add_listener(buffer, &bufferListener, &frame);

    const int32_t targetWidth = client.configuredWidth > 0 ? client.configuredWidth : static_cast<int32_t>(width);
    const int32_t targetHeight = client.configuredHeight > 0 ? client.configuredHeight : static_cast<int32_t>(height);
    wp_viewport_set_destination(client.viewport, targetWidth, targetHeight);
    auto *opaque = wl_compositor_create_region(client.compositor);
    wl_region_add(opaque, 0, 0, targetWidth, targetHeight);
    wl_surface_set_opaque_region(client.surface, opaque);
    wl_region_destroy(opaque);

    auto *feedback = wp_presentation_feedback(client.presenter, client.surface);
    wp_presentation_feedback_add_listener(feedback, &feedbackListener, &client);
    ++client.pending;
    ++client.submitted;
    wl_surface_attach(client.surface, buffer, 0, 0);
    wl_surface_damage_buffer(client.surface, 0, 0, width, height);
    wl_surface_commit(client.surface);
}

struct Pipeline {
    GstElement *element;
    ~Pipeline()
    {
        gst_element_set_state(element, GST_STATE_NULL);
        gst_object_unref(element);
    }
};

int play(const char *input, const char *output, bool fullscreen)
{
    Client client;
    GError *error = nullptr;
    auto *element = gst_parse_launch(
        "filesrc name=input ! h265parse name=parser ! v4l2h265dec capture-io-mode=dmabuf ! "
        "video/x-raw(memory:DMABuf),format=DMA_DRM,drm-format=P010 ! "
        "appsink name=frames sync=true max-buffers=3", &error);
    if (error) {
        const std::string message = error->message;
        g_error_free(error);
        if (element)
            gst_object_unref(element);
        throw std::runtime_error(message);
    }
    require(element, "Cannot create Iris decode pipeline");
    Pipeline pipeline{element};
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> inputElement(
        gst_bin_get_by_name(GST_BIN(element), "input"), gst_object_unref);
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> parser(
        gst_bin_get_by_name(GST_BIN(element), "parser"), gst_object_unref);
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> sink(
        gst_bin_get_by_name(GST_BIN(element), "frames"), gst_object_unref);
    require(inputElement && parser && sink, "Incomplete Iris decode pipeline");
    std::unique_ptr<GstPad, decltype(&gst_object_unref)> parserOutput(
        gst_element_get_static_pad(parser.get(), "src"), gst_object_unref);
    require(parserOutput != nullptr, "Iris parser has no output pad");
    g_object_set(inputElement.get(), "location", input, nullptr);
    static auto callbacks = [] {
        GstAppSinkCallbacks value{};
        value.propose_allocation = [](GstAppSink *, GstQuery *query, gpointer) -> gboolean {
            gst_query_add_allocation_meta(query, GST_VIDEO_META_API_TYPE, nullptr);
            return TRUE;
        };
        return value;
    }();
    gst_app_sink_set_callbacks(GST_APP_SINK(sink.get()), &callbacks, nullptr, nullptr);

    openWindow(client, output, fullscreen);
    require(gst_element_set_state(element, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE, "Iris pipeline refused playback");
    std::unique_ptr<GstBus, decltype(&gst_object_unref)> bus(gst_element_get_bus(element), gst_object_unref);
    bool eos = false;
    const auto deadline = Clock::now() + 20s;
    while (!client.closeRequested && Clock::now() < deadline) {
        client.dispatch(0);
        if (auto *message = gst_bus_pop_filtered(bus.get(), GST_MESSAGE_ERROR)) {
            gst_message_parse_error(message, &error, nullptr);
            gst_message_unref(message);
            const std::string text = error ? error->message : "Iris pipeline error";
            g_clear_error(&error);
            throw std::runtime_error(text);
        }
        if (client.frames.size() >= 8) {
            client.dispatch(5);
            continue;
        }
        std::unique_ptr<GstSample, decltype(&gst_sample_unref)> sample(
            gst_app_sink_try_pull_sample(GST_APP_SINK(sink.get()), 5 * GST_MSECOND), gst_sample_unref);
        if (!sample) {
            eos = gst_app_sink_is_eos(GST_APP_SINK(sink.get()));
            if (eos)
                break;
            continue;
        }
        GstVideoInfoDmaDrm format{};
        const GstCaps *caps = gst_sample_get_caps(sample.get());
        require(gst_video_info_dma_drm_from_caps(&format, caps) && format.drm_fourcc == DRM_FORMAT_P010 &&
                format.drm_modifier == DRM_FORMAT_MOD_LINEAR, "Expected linear P010 from Iris");
        if (client.submitted == 0)
            configureColor(client, format.vinfo, caps, parserOutput.get());
        submit(client, sample.get(), format);
    }
    for (auto drain = Clock::now() + 1s; client.pending && Clock::now() < drain;)
        client.dispatch(20);
    if (!client.closeRequested) {
        wl_surface_attach(client.surface, nullptr, 0, 0);
        wl_surface_commit(client.surface);
        for (auto drain = Clock::now() + 1s; !client.frames.empty() && Clock::now() < drain;)
            client.dispatch(20);
    }
    require(!client.dmabufFeedback.invalid, "Invalid Wayland DMA-BUF feedback");
    std::printf("dmabuf_feedback_updates=%u peak_scanout_tranches=%u linear_p010_in_scanout_tranche=%d\n",
        client.dmabufFeedback.updates, client.dmabufFeedback.peakScanoutTranches,
        client.dmabufFeedback.advertisedLinearP010);
    std::printf("submitted=%u presented=%u zero_copy=%u discarded=%u pending=%u span_ns=%llu eos=%d\n",
        client.submitted, client.presented, client.zeroCopy, client.discarded, client.pending,
        static_cast<unsigned long long>(client.lastPresentation - client.firstPresentation), eos);
    return eos && client.presented > 0 && client.pending == 0 ? 0 : 1;
}
}

int main(int argc, char **argv)
{
    const bool testCaps = argc == 2 && !std::strcmp(argv[1], "--check-hdr-caps");
    if (!testCaps && (argc != 4 || (std::strcmp(argv[3], "fullscreen") && std::strcmp(argv[3], "windowed")))) {
        std::fprintf(stderr, "Usage: %s INPUT.hevc OUTPUT fullscreen|windowed\n", argv[0]);
        return 64;
    }
    gst_init(nullptr, nullptr);
    try {
        if (testCaps) {
            checkHdrCaps();
            return 0;
        }
        return play(argv[1], argv[2], !std::strcmp(argv[3], "fullscreen"));
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
