// SPDX-License-Identifier: MIT
// Host-side AArch64 Bionic smoke test. Requires Android linkerconfig, no GPU.
#include <android/dlext.h>
#include <dlfcn.h>
#include <hardware/hwvulkan.h>
#include <stdio.h>
#include <string.h>

extern "C" android_namespace_t* android_get_exported_namespace(const char*);

int main() {
    setbuf(stdout, nullptr);
    android_dlextinfo info{};
    info.flags = ANDROID_DLEXT_USE_NAMESPACE;
    info.library_namespace = android_get_exported_namespace("sphal");
    if (!info.library_namespace) {
        fputs("Missing sphal namespace\n", stderr);
        return 1;
    }
    const struct {
        const char* path;
        const char* symbol;
    } drivers[] = {
        {"/vendor/lib64/egl/libEGL_mesa.so", "eglGetProcAddress"},
        {"/vendor/lib64/egl/libGLESv1_CM_mesa.so", "glGetString"},
        {"/vendor/lib64/egl/libGLESv2_mesa.so", "glGetString"},
        {"/vendor/lib64/hw/vulkan.freedreno.so", HAL_MODULE_INFO_SYM_AS_STR},
    };
    for (const auto& driver : drivers) {
        auto handle = android_dlopen_ext(driver.path, RTLD_NOW | RTLD_LOCAL, &info);
        auto symbol = handle ? dlsym(handle, driver.symbol) : nullptr;
        if (!symbol) {
            fprintf(stderr, "%s: %s\n", driver.path, dlerror());
            return 1;
        }
        Dl_info origin{};
        if (!dladdr(symbol, &origin) || strcmp(origin.dli_fname, driver.path)) {
            fprintf(stderr, "Unexpected provider for %s\n", driver.symbol);
            return 1;
        }
        if (!strcmp(driver.symbol, "eglGetProcAddress")) {
            using Lookup = void (*(*)(const char*))();
            if (!reinterpret_cast<Lookup>(symbol)("eglCreateImageKHR")) return 1;
        }
        if (!strcmp(driver.symbol, HAL_MODULE_INFO_SYM_AS_STR)) {
            auto module = static_cast<hw_module_t*>(symbol);
            if (module->tag != HARDWARE_MODULE_TAG || !module->id ||
                strcmp(module->id, HWVULKAN_HARDWARE_MODULE_ID) ||
                !module->methods || !module->methods->open) return 1;
            hw_device_t* device = nullptr;
            if (module->methods->open(module, HWVULKAN_DEVICE_0, &device) || !device ||
                device->tag != HARDWARE_DEVICE_TAG) return 1;
            auto vk = reinterpret_cast<hwvulkan_device_t*>(device);
            uint32_t count = 0;
            if (!vk->GetInstanceProcAddr || !vk->CreateInstance ||
                !vk->EnumerateInstanceExtensionProperties ||
                vk->EnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS ||
                !count) return 1;
            printf("Vulkan instance extensions %u\n", count);
            VkInstanceCreateInfo ci{};
            ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            VkInstance instance = VK_NULL_HANDLE;
            auto result = vk->CreateInstance(&ci, nullptr, &instance);
            if (result != VK_SUCCESS || !instance) {
                fprintf(stderr, "vkCreateInstance failed (%d)\n", result);
                return 1;
            }
            auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(
                vk->GetInstanceProcAddr(instance, "vkDestroyInstance"));
            if (!destroy || !vk->GetInstanceProcAddr(instance, "vkEnumeratePhysicalDevices"))
                return 1;
            destroy(instance, nullptr);
            puts("PASS Vulkan instance");
            if (device->close && device->close(device)) return 1;
        }
        printf("PASS sphal %s %s\n", driver.path, driver.symbol);
    }
}
