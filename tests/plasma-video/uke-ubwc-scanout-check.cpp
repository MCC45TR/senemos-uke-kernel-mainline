// SPDX-License-Identifier: MIT
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <gbm.h>
#include <libdrm/drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <unistd.h>

namespace {
constexpr unsigned width = 3200;
constexpr unsigned height = 2136;
constexpr uint64_t ubwc = DRM_FORMAT_MOD_QCOM_COMPRESSED;

[[noreturn]] void fail(const char *stage, int error) {
    std::fprintf(stderr, "%s failed (%#x)\n", stage, error);
    std::exit(EXIT_FAILURE);
}

struct File {
    const int fd;
    explicit File(int value) : fd(value) {}
    ~File() { if (fd >= 0) close(fd); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
};

template<class Function> Function eglProc(const char *name) {
    auto function = reinterpret_cast<Function>(eglGetProcAddress(name));
    if (!function)
        fail(name, eglGetError());
    return function;
}

void render(EGLDisplay display, GLuint framebuffer, GLuint texture, EGLImageKHR image) {
    auto bindImage = eglProc<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>("glEGLImageTargetTexture2DOES");
    glBindTexture(GL_TEXTURE_2D, texture);
    bindImage(GL_TEXTURE_2D, image);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    auto status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        fail("GPU rendering to UBWC EGL image", status);
    glViewport(0, 0, width, height);
    glClearColor(0.125f, 0.5f, 0.75f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    auto error = glGetError();
    if (error != GL_NO_ERROR)
        fail("GPU clear", error);
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &texture);
    eglProc<PFNEGLDESTROYIMAGEKHRPROC>("eglDestroyImageKHR")(display, image);
}

void verifyFormat(gbm_device *device, EGLDisplay display, int kms, uint32_t format, const char *name) {
    std::printf("format=%s\n", name);
    std::unique_ptr<gbm_bo, decltype(&gbm_bo_destroy)> buffer(
        gbm_bo_create_with_modifiers2(device, width, height, format, &ubwc, 1,
                                      GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT),
        gbm_bo_destroy);
    if (!buffer)
        fail("GBM render and scanout UBWC allocation", errno);
    if (gbm_bo_get_modifier(buffer.get()) != ubwc || gbm_bo_get_plane_count(buffer.get()) != 1)
        fail("GBM UBWC modifier and RGB plane count", 0);

    File dmaBuf(gbm_bo_get_fd_for_plane(buffer.get(), 0));
    if (dmaBuf.fd < 0)
        fail("GBM DMA-BUF export", errno);
    const uint32_t pitch = gbm_bo_get_stride_for_plane(buffer.get(), 0);
    const uint32_t offset = gbm_bo_get_offset(buffer.get(), 0);
    const EGLint attributes[] = {
        EGL_WIDTH, width,
        EGL_HEIGHT, height,
        EGL_LINUX_DRM_FOURCC_EXT, static_cast<EGLint>(format),
        EGL_DMA_BUF_PLANE0_FD_EXT, dmaBuf.fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT, static_cast<EGLint>(offset),
        EGL_DMA_BUF_PLANE0_PITCH_EXT, static_cast<EGLint>(pitch),
        EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, static_cast<EGLint>(static_cast<uint32_t>(ubwc)),
        EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, static_cast<EGLint>(ubwc >> 32),
        EGL_NONE
    };
    auto createImage = eglProc<PFNEGLCREATEIMAGEKHRPROC>("eglCreateImageKHR");
    EGLImageKHR image = createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes);
    if (image == EGL_NO_IMAGE_KHR)
        fail("EGL import of GPU-produced UBWC DMA-BUF", eglGetError());
    GLuint texture = 0;
    GLuint framebuffer = 0;
    glGenTextures(1, &texture);
    glGenFramebuffers(1, &framebuffer);
    render(display, framebuffer, texture, image);
    std::printf("gpu_rendered=1 pitch=%u offset=%u modifier=%#llx\n", pitch, offset,
                static_cast<unsigned long long>(ubwc));

    uint32_t handles[4] = {};
    uint32_t pitches[4] = {pitch};
    uint32_t offsets[4] = {offset};
    uint64_t modifiers[4] = {ubwc};
    uint32_t id = 0;
    if (drmPrimeFDToHandle(kms, dmaBuf.fd, &handles[0]))
        fail("DPU PRIME import of the same DMA-BUF", errno);
    if (drmModeAddFB2WithModifiers(kms, width, height, format, handles, pitches, offsets,
                                   modifiers, &id, DRM_MODE_FB_MODIFIERS))
        fail("DPU UBWC framebuffer admission", errno);

    std::unique_ptr<drmModeFB2, decltype(&drmModeFreeFB2)> fb(drmModeGetFB2(kms, id), drmModeFreeFB2);
    const bool matched = fb && fb->width == width && fb->height == height && fb->pixel_format == format &&
                         fb->modifier == ubwc && fb->pitches[0] == pitch && fb->offsets[0] == offset;
    if (drmModeRmFB(kms, id) || drmCloseBufferHandle(kms, handles[0]))
        fail("DPU test framebuffer cleanup", errno);
    if (!matched)
        fail("DPU framebuffer metadata comparison", 0);
    std::printf("same_dmabuf_imported=1 dpu_fb_metadata_verified=1\n");
}
}

int main(int argc, char **argv) {
    if (argc != 4 || (std::strcmp(argv[3], "XR24") && std::strcmp(argv[3], "AR30"))) {
        std::fprintf(stderr, "Usage: %s RENDER_NODE DISPLAY_NODE XR24|AR30\n", argv[0]);
        return EXIT_FAILURE;
    }
    File renderNode(open(argv[1], O_RDWR | O_CLOEXEC));
    File kms(open(argv[2], O_RDWR | O_CLOEXEC));
    if (renderNode.fd < 0 || kms.fd < 0)
        fail("DRM nodes", errno);
    uint64_t modifiersSupported = 0;
    if (drmGetCap(kms.fd, DRM_CAP_ADDFB2_MODIFIERS, &modifiersSupported) || !modifiersSupported)
        fail("DPU DRM_CAP_ADDFB2_MODIFIERS", errno);

    std::unique_ptr<gbm_device, decltype(&gbm_device_destroy)> device(gbm_create_device(renderNode.fd), gbm_device_destroy);
    if (!device)
        fail("GBM render device", errno);
    auto platformDisplay = eglProc<PFNEGLGETPLATFORMDISPLAYEXTPROC>("eglGetPlatformDisplayEXT");
    EGLDisplay display = platformDisplay(EGL_PLATFORM_GBM_KHR, device.get(), nullptr);
    if (!eglInitialize(display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_ES_API))
        fail("GBM EGL initialization", eglGetError());
    EGLConfig config = nullptr;
    EGLint count = 0;
    const EGLint configAttributes[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_NONE
    };
    if (!eglChooseConfig(display, configAttributes, &config, 1, &count))
        fail("GBM EGL window config", eglGetError());
    if (count != 1)
        fail("GBM EGL window config selection", 0);
    const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
    if (context == EGL_NO_CONTEXT)
        fail("EGL context creation", eglGetError());
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
        fail("surfaceless EGL context", eglGetError());
    const auto *renderer = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    if (!renderer || (!std::strstr(renderer, "Adreno") && !std::strstr(renderer, "FD73")))
        fail("Adreno hardware renderer", 0);
    std::printf("renderer=%s\n", renderer);
    verifyFormat(device.get(), display, kms.fd,
                 std::strcmp(argv[3], "XR24") == 0 ? DRM_FORMAT_XRGB8888 : DRM_FORMAT_ARGB2101010, argv[3]);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglTerminate(display);
}
