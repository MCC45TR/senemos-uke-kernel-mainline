// SPDX-License-Identifier: MIT
// Private ARM64 QEMU guest only. Use the primary node of the virtual KMS device.
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <drm.h>
#include <drm_mode.h>
#include <drm_fourcc.h>

#define REQUIRE(condition) do { if (!(condition)) { \
    fprintf(stderr, "VKMS failure at %d (%s), errno=%d\n", __LINE__, #condition, errno); return false; \
} } while (0)

static int kms = -1;
static bool openKms() {
    REQUIRE(access("/uke-vkms-guest", F_OK) == 0);
    char path[256]{};
    auto n = readlink("/sys/class/drm/card1", path, sizeof(path)-1);
    REQUIRE(n > 0 && strstr(path, "vkms"));
    kms = open("/dev/dri/card1", O_RDWR | O_CLOEXEC);
    REQUIRE(kms >= 0);
    char name[32]{};
    drm_version version{};
    version.name = name;
    version.name_len = sizeof(name)-1;
    REQUIRE(!ioctl(kms, DRM_IOCTL_VERSION, &version) && !strcmp(name, "vkms"));
    puts("PASS virtual KMS device");
    return true;
}

struct Display {
    uint32_t crtc, framebuffer, gem, connector;
    buffer_handle_t handle, imported;
    uint64_t sequence;
};

static bool present(gralloc_module_t* module, AIMapper* mapper, alloc_device_t* alloc,
                    unsigned index, Display& display) {
    drm_mode_card_res res{};
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETRESOURCES, &res));
    REQUIRE(res.count_connectors == 2 && res.count_crtcs == 2);
    uint32_t connectors[16]{}, crtcs[16]{};
    res.connector_id_ptr = reinterpret_cast<uintptr_t>(connectors);
    res.crtc_id_ptr = reinterpret_cast<uintptr_t>(crtcs);
    res.count_encoders = res.count_fbs = 0;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETRESOURCES, &res));
    drm_mode_get_connector conn{};
    conn.connector_id = connectors[index];
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCONNECTOR, &conn));
    drm_mode_modeinfo modes[128]{};
    REQUIRE(conn.count_modes && conn.count_modes <= 128);
    conn.modes_ptr = reinterpret_cast<uintptr_t>(modes);
    conn.count_encoders = conn.count_props = 0;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCONNECTOR, &conn));
    auto mode = modes[0];
    for (unsigned i = 0; i < conn.count_modes && i < 128; ++i)
        if (modes[i].hdisplay == (index ? 800 : 640) && modes[i].vdisplay == (index ? 600 : 480)) mode = modes[i];
    int width = mode.hdisplay, height = mode.vdisplay;
    REQUIRE(width && width <= 4096 && height && height <= 4096);
    REQUIRE(width == (index ? 800 : 640) && height == (index ? 600 : 480));
    buffer_handle_t handle = nullptr;
    int stride = 0;
    constexpr int cpu = GRALLOC_USAGE_SW_READ_OFTEN | GRALLOC_USAGE_SW_WRITE_OFTEN;
    REQUIRE(!alloc->alloc(alloc, width, height, HAL_PIXEL_FORMAT_RGBA_8888,
                          cpu | GRALLOC_USAGE_HW_COMPOSER, &handle, &stride));
    REQUIRE(handle && stride >= width);
    // CrOS gralloc0 GRALLOC_DRM_GET_BUFFER_INFO from AOSP external/minigbm.
    struct {
        uint32_t format;
        int count, fds[4];
        uint64_t modifier;
        uint32_t offsets[4], pitches[4];
    } info{};
    REQUIRE(!module->perform(module, 4, handle, &info));
    REQUIRE(info.count == 1 && info.format == DRM_FORMAT_ABGR8888 && info.pitches[0] == 4U * stride);
    buffer_handle_t imported = nullptr;
    REQUIRE(!mapper->v5.importBuffer(handle, &imported) && imported);
    ARect region{0, 0, width, height};
    void* data = nullptr;
    REQUIRE(!mapper->v5.lock(imported, cpu, region, -1, &data) && data);
    auto pixels = static_cast<uint32_t*>(data);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            pixels[y * stride + x] = 0xff000000u | (index << 23) | (x << 8) | (y & 255);
    int fence = -1;
    REQUIRE(!mapper->v5.unlock(imported, &fence) && fence == -1);
    REQUIRE(!module->lock(module, handle, GRALLOC_USAGE_SW_READ_OFTEN, 0, 0, width, height, &data) && data);
    pixels = static_cast<uint32_t*>(data);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            REQUIRE(pixels[y * stride + x] == (0xff000000u | (index << 23) | (x << 8) | (y & 255)));
    REQUIRE(!module->unlock(module, handle));
    printf("PASS Mapper5 import and shared RGBA readback %dx%d stride=%d\n", width, height, stride);

    drm_prime_handle prime{};
    prime.fd = info.fds[0];
    REQUIRE(!ioctl(kms, DRM_IOCTL_PRIME_FD_TO_HANDLE, &prime));
    drm_mode_fb_cmd2 fb{};
    fb.width = width;
    fb.height = height;
    fb.pixel_format = info.format;
    fb.handles[0] = prime.handle;
    fb.offsets[0] = info.offsets[0];
    fb.pitches[0] = info.pitches[0];
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_ADDFB2, &fb));
    drm_mode_crtc crtc{};
    crtc.crtc_id = crtcs[index];
    crtc.fb_id = fb.fb_id;
    crtc.set_connectors_ptr = reinterpret_cast<uintptr_t>(&connectors[index]);
    crtc.count_connectors = 1;
    crtc.mode_valid = 1;
    crtc.mode = mode;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_SETCRTC, &crtc));
    drm_mode_crtc actual{};
    actual.crtc_id = crtc.crtc_id;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCRTC, &actual));
    REQUIRE(actual.mode_valid && actual.fb_id == fb.fb_id &&
            actual.mode.hdisplay == width && actual.mode.vdisplay == height);
    drm_crtc_get_sequence seq{};
    seq.crtc_id = crtc.crtc_id;
    REQUIRE(!ioctl(kms, DRM_IOCTL_CRTC_GET_SEQUENCE, &seq) && seq.active);
    display = {crtc.crtc_id, fb.fb_id, prime.handle, conn.connector_id, handle, imported, seq.sequence};
    return true;
}

static bool setSecondary(const Display& primary, const Display& secondary, bool connected) {
    constexpr auto status = "/config/vkms/vkms-uke/connectors/connector1/status";
    int fd = open(status, O_WRONLY | O_CLOEXEC);
    REQUIRE(fd >= 0);
    REQUIRE(write(fd, connected ? "1" : "2", 1) == 1);
    REQUIRE(!close(fd));
    drm_mode_get_connector conn{};
    conn.connector_id = secondary.connector;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCONNECTOR, &conn));
    REQUIRE(conn.connection == (connected ? 1u : 2u));
    REQUIRE(!connected || conn.count_modes);
    drm_mode_crtc crtc{};
    crtc.crtc_id = primary.crtc;
    REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCRTC, &crtc));
    REQUIRE(crtc.mode_valid && crtc.fb_id == primary.framebuffer);
    drm_crtc_get_sequence seq{};
    seq.crtc_id = primary.crtc;
    REQUIRE(!ioctl(kms, DRM_IOCTL_CRTC_GET_SEQUENCE, &seq) && seq.active);
    auto previous = seq.sequence;
    usleep(120000);
    REQUIRE(!ioctl(kms, DRM_IOCTL_CRTC_GET_SEQUENCE, &seq) && seq.active && seq.sequence > previous);
    return true;
}

static bool scanout(gralloc_module_t* module, AIMapper* mapper) {
    alloc_device_t* alloc = nullptr;
    REQUIRE(!gralloc_open(&module->common, &alloc) && alloc);
    Display displays[2]{};
    for (unsigned i = 0; i < 2; ++i)
        REQUIRE(present(module, mapper, alloc, i, displays[i]));
    REQUIRE(displays[0].framebuffer != displays[1].framebuffer && displays[0].gem != displays[1].gem);
    usleep(150000);
    // Release the secondary, disconnect and recreate it, then verify both outputs.
    for (int step = 0; step < 3; ++step) {
        auto& d = displays[step == 2 ? 0 : 1];
        drm_mode_crtc active{};
        active.crtc_id = d.crtc;
        REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_GETCRTC, &active));
        REQUIRE(active.mode_valid && active.fb_id == d.framebuffer);
        drm_crtc_get_sequence seq{};
        seq.crtc_id = d.crtc;
        REQUIRE(!ioctl(kms, DRM_IOCTL_CRTC_GET_SEQUENCE, &seq) && seq.active && seq.sequence > d.sequence);
        REQUIRE(!ioctl(kms, DRM_IOCTL_MODE_RMFB, &d.framebuffer));
        drm_gem_close gem{};
        gem.handle = d.gem;
        REQUIRE(!ioctl(kms, DRM_IOCTL_GEM_CLOSE, &gem));
        REQUIRE(!mapper->v5.freeBuffer(d.imported));
        REQUIRE(!alloc->free(alloc, d.handle));
        if (step == 0) {
            REQUIRE(setSecondary(displays[0], d, false));
            REQUIRE(setSecondary(displays[0], d, true));
            REQUIRE(present(module, mapper, alloc, 1, d));
            usleep(150000);
            puts("PASS VKMS secondary reconnect with primary active");
        }
    }
    REQUIRE(!gralloc_close(alloc));
    close(kms);
    puts("PASS VKMS two framebuffers, active modes, vblank and release");
    return true;
}
#undef REQUIRE
