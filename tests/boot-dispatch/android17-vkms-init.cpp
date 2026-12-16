// SPDX-License-Identifier: MIT
// Diskless ARM64 QEMU guest init. Only accepts the test machine.
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

static bool enable(const std::string& path) {
    int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = write(fd, "1", 1) == 1;
    return close(fd) == 0 && ok;
}

static bool configureDisplays() {
    if (mkdir("/config", 0755) || mount("configfs", "/config", "configfs", 0, nullptr))
        return false;
    const std::string base = "/config/vkms/vkms-uke";
    if (mkdir(base.c_str(), 0755)) return false;
    for (const char* id : {"0", "1"}) {
        auto plane = base + "/planes/plane" + id;
        auto crtc = base + "/crtcs/crtc" + id;
        auto encoder = base + "/encoders/encoder" + id;
        auto connector = base + "/connectors/connector" + id;
        for (const auto& dir : {plane, crtc, encoder, connector})
            if (mkdir(dir.c_str(), 0755)) return false;
        if (symlink(crtc.c_str(), (plane + "/possible_crtcs/crtc" + id).c_str()) ||
            symlink(crtc.c_str(), (encoder + "/possible_crtcs/crtc" + id).c_str()) ||
            symlink(encoder.c_str(), (connector + "/possible_encoders/encoder" + id).c_str()) ||
            !enable(plane + "/type") || !enable(connector + "/status")) return false;
    }
    return enable(base + "/enabled");
}

int main() {
    if (getpid() != 1 || access("/uke-vkms-guest", F_OK)) return 2;
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, nullptr) ||
        mount("proc", "/proc", "proc", 0, nullptr) ||
        mount("sysfs", "/sys", "sysfs", 0, nullptr)) return 2;
    char model[128]{};
    auto f = std::fopen("/proc/device-tree/compatible", "r");
    if (!f || !std::fread(model, 1, sizeof(model)-1, f) || std::strcmp(model, "linux,dummy-virt")) return 2;
    std::fclose(f);
    std::puts("UKE VKMS diskless guest");
    std::fflush(stdout);
    if (!configureDisplays()) {
        std::perror("VKMS configfs");
        reboot(RB_POWER_OFF);
        return 2;
    }
    auto child = fork();
    if (!child) {
        execl("/system/bin/uke-mesa-probe", "uke-mesa-probe", "--vkms", nullptr);
        std::perror("exec");
        _exit(2);
    }
    int status = 0;
    if (child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status))
        std::puts("PASS guest graphics");
    else
        std::printf("FAIL guest graphics status=%d\n", status);
    std::fflush(stdout);
    reboot(RB_POWER_OFF);
    return 2;
}
