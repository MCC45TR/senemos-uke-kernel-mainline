// SPDX-License-Identifier: MIT
// Android 17 ARM64 VM only. Exercise the platform V2 client against the V3 HAL.
#include <aidl/android/hardware/graphics/allocator/IAllocator.h>
#include <android/binder_manager.h>
#include <android/hardware_buffer.h>
#include <cstring>
#include <vndk/hardware_buffer.h>
#include <unistd.h>

using namespace aidl::android::hardware::graphics::allocator;
using namespace aidl::android::hardware::graphics::common;

int main() {
    if (getuid() != 2000) return 10;
    const char* instance = "android.hardware.graphics.allocator.IAllocator/default";
    ndk::SpAIBinder service;
    for (int i = 0; i < 60 && !service.get(); ++i) {
        service = ndk::SpAIBinder(AServiceManager_checkService(instance));
        if (!service.get()) usleep(100000);
    }
    if (!service.get() || !AIBinder_isRemote(service.get())) return 11;
    auto allocator = IAllocator::fromBinder(service);
    if (!allocator) return 12;
    int32_t version = 0;
    std::string mapper;
    if (!allocator->getInterfaceVersion(&version).isOk() || version != 3) return 13;
    if (!allocator->getIMapperLibrarySuffix(&mapper).isOk() || mapper != "minigbm") return 14;
    BufferDescriptorInfo info{};
    std::memcpy(info.name.data(), "uke-allocator", sizeof("uke-allocator"));
    info.width = 320;
    info.height = 240;
    info.layerCount = 1;
    info.format = PixelFormat::RGBA_8888;
    info.usage = static_cast<BufferUsage>(AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                                          AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN);
    bool supported = false;
    if (!allocator->isSupported(info, &supported).isOk() || !supported) return 15;
    AllocationResult result;
    if (!allocator->allocate2(info, 2, &result).isOk()) return 16;
    if (result.stride < info.width || result.buffers.size() != 2) return 17;
    for (auto& handle : result.buffers) {
        if (handle.fds.empty() || handle.fds[0].get() < 0 || handle.ints.empty()) return 18;
    }
    if (result.buffers[0].fds[0].get() == result.buffers[1].fds[0].get()) return 19;
    AHardwareBuffer_Desc desc{};
    desc.width = info.width;
    desc.height = info.height;
    desc.layers = info.layerCount;
    desc.stride = result.stride;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = static_cast<uint64_t>(info.usage);
    AHardwareBuffer* buffers[2]{};
    for (int i = 0; i < 2; ++i) {
        auto& src = result.buffers[i];
        if (src.fds.size() > 8 || src.ints.size() > 1024) return 20;
        auto* native = native_handle_create(src.fds.size(), src.ints.size());
        if (!native) return 21;
        for (size_t j = 0; j < src.fds.size(); ++j) native->data[j] = src.fds[j].get();
        std::memcpy(native->data + src.fds.size(), src.ints.data(), src.ints.size() * sizeof(int));
        int rc = AHardwareBuffer_createFromHandle(&desc, native,
                AHARDWAREBUFFER_CREATE_FROM_HANDLE_METHOD_CLONE, &buffers[i]);
        // The binder result still owns all file descriptors.
        native_handle_delete(native);
        if (rc || !buffers[i]) return 22;
    }
    result.buffers.clear();
    // Fill both before checking either one so aliasing cannot pass.
    for (int i = 0; i < 4; ++i) {
        void* address = nullptr;
        auto* buffer = buffers[i % 2];
        auto usage = i < 2 ? AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN : AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
        if (AHardwareBuffer_lock(buffer, usage, -1, nullptr, &address) || !address) return 23;
        auto pixels = static_cast<uint32_t*>(address);
        for (unsigned y = 0; y < desc.height; ++y) {
            for (unsigned x = 0; x < desc.width; ++x) {
                auto& pixel = pixels[y * desc.stride + x];
                uint32_t value = 0xff000000U | ((i % 2) << 22) | (x << 8) | y;
                if (i < 2) pixel = value;
                else if (pixel != value) return 24;
            }
        }
        if (AHardwareBuffer_unlock(buffer, nullptr)) return 25;
    }
    for (auto* buffer : buffers) AHardwareBuffer_release(buffer);
    return 0;
}
