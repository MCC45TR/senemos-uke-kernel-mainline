// SPDX-License-Identifier: MIT
// Android 17 ARM64 VM only. Leave the single composer client to SurfaceFlinger.
#include <aidl/android/hardware/graphics/composer3/IComposer.h>
#include <android/binder_manager.h>
#include <unistd.h>

using namespace aidl::android::hardware::graphics::composer3;

int main() {
    if (getuid() != 2000) return 10;
    const char* instance = "android.hardware.graphics.composer3.IComposer/default";
    if (!AServiceManager_isDeclared(instance)) return 16;
    ndk::SpAIBinder service;
    for (int i = 0; i < 60 && !service.get(); ++i) {
        service = ndk::SpAIBinder(AServiceManager_checkService(instance));
        if (!service.get()) usleep(100000);
    }
    if (!service.get() || !AIBinder_isRemote(service.get())) return 11;
    auto composer = IComposer::fromBinder(service);
    if (!composer) return 12;
    int32_t version = 0;
    if (!composer->getInterfaceVersion(&version).isOk() || version != IComposer::version) return 13;
    std::string hash;
    if (!composer->getInterfaceHash(&hash).isOk() || hash != IComposer::hash) return 14;
    std::vector<Capability> capabilities;
    if (!composer->getCapabilities(&capabilities).isOk()) return 15;
    bool lifecycle = false, config = false;
    for (auto cap : capabilities) {
        if (cap == Capability::LAYER_LIFECYCLE_BATCH_COMMAND) lifecycle = true;
        if (cap == Capability::DISPLAY_COMMAND_CONFIG_CHANGE) config = true;
    }
    if (!lifecycle || !config) return 17;
    return 0;
}
