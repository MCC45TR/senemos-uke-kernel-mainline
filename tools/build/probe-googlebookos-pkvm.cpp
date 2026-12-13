// SPDX-License-Identifier: MIT
#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <linux/kvm.h>
#include <sys/ioctl.h>
#include <unistd.h>

#if !defined(__aarch64__)
#error This probe requires AArch64.
#endif

// Sources for the Android capability number and INFO structure:
// https://android.googlesource.com/kernel/common/+/refs/heads/android16-6.12/include/uapi/linux/kvm.h
// https://android.googlesource.com/kernel/common/+/refs/heads/android16-6.12/arch/arm64/include/uapi/asm/kvm.h
constexpr unsigned long android_protected_vm_cap = 0xffbadab1UL;
constexpr unsigned int android_protected_vm_info = 1;
constexpr unsigned long arm_protected_vm_type = 1UL << 31;

struct ProtectedVmInfo {
    std::uint64_t firmware_size;
    std::uint32_t ffa_version;
    std::uint32_t padding;
    std::uint64_t reserved[6];
};
static_assert(sizeof(ProtectedVmInfo) == 64);

int main() {
    const int vsock = open("/dev/vhost-vsock", O_RDWR | O_CLOEXEC);
    const int vsock_error = vsock < 0 ? errno : 0;
    std::printf("vhost_vsock_open_errno=%d\n", vsock_error);
    if (vsock >= 0)
        close(vsock);

    const int kvm = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (kvm < 0) {
        std::printf("kvm_open_errno=%d\n", errno);
        return 0;
    }

    const int api = ioctl(kvm, KVM_GET_API_VERSION, 0UL);
    std::printf("kvm_api=%d\n", api);
    if (api != KVM_API_VERSION) {
        close(kvm);
        return 1;
    }

    const int android_cap = ioctl(kvm, KVM_CHECK_EXTENSION, android_protected_vm_cap);
    const int cap_error = android_cap < 0 ? errno : 0;
    std::printf("android_protected_vm_cap=%d\nandroid_cap_errno=%d\n", android_cap, cap_error);

    const int vm = ioctl(kvm, KVM_CREATE_VM, arm_protected_vm_type);
    const int create_error = vm < 0 ? errno : 0;
    std::printf("arm_protected_vm_created=%d\narm_protected_vm_create_errno=%d\n",
                vm >= 0, create_error);
    if (vm >= 0) {
        ProtectedVmInfo info{};
        kvm_enable_cap request{};
        request.cap = android_protected_vm_cap;
        request.flags = android_protected_vm_info;
        request.args[0] = reinterpret_cast<std::uintptr_t>(&info);
        const int result = ioctl(vm, KVM_ENABLE_CAP, &request);
        const int info_error = result < 0 ? errno : 0;
        std::printf("android_firmware_info_result=%d\nandroid_firmware_info_errno=%d\n",
                    result, info_error);
        if (result == 0) {
            std::printf("android_pvmfw_bytes=%" PRIu64 "\nandroid_ffa_version=%" PRIu32 "\n",
                        info.firmware_size, info.ffa_version);
        }
        close(vm);
    }
    close(kvm);
    return 0;
}
