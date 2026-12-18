// SPDX-License-Identifier: MIT
// Private diskless VM only. No Android binary is executed.
#include "../../boot/session/rom-source.hpp"
#include <cstdio>
#include <fstream>
#include <sys/reboot.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>

using namespace uke::session;
static void check(bool ok, const char* what) {
    if (!ok) throw std::system_error(errno, std::generic_category(), what);
}
static std::string readFile(const std::string& path) {
    std::ifstream source(path);
    check(source.good(), path.c_str());
    return {std::istreambuf_iterator<char>(source), {}};
}

static void readPackage(const char* role, const char* name) {
    const auto path = std::string("/android/") + role + "/priv-app/" + name + "/" + name + ".apk";
    frames::Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    struct stat st{};
    check(fd.value >= 0 && !fstat(fd.value, &st) && S_ISREG(st.st_mode) &&
          st.st_size >= 4 && st.st_size <= (512 << 20), path.c_str());
    std::array<char, 131072> buffer;
    off_t total = 0;
    for (;;) {
        const auto n = read(fd.value, buffer.data(), buffer.size());
        check(n >= 0 && (total || (n >= 4 && !memcmp(buffer.data(), "PK\003\004", 4))), path.c_str());
        if (!n) break;
        total += n;
    }
    check(total == st.st_size, "partial package read");
    dprintf(2, "PASS verified read %s %lld bytes\n", name, static_cast<long long>(total));
}

static void exercise(const std::string& record, const std::string& id) {
    check(!mkdir("/source", 0700) && !mkdir("/stage", 0700) && !mkdir("/android", 0700), "scratch");
    check(!mount("paired", "/source", "9p", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC,
                 "trans=virtio,version=9p2000.L,msize=131072"), "read-only fixture");
    frames::Fd dir(open("/source", O_DIRECTORY | O_PATH | O_CLOEXEC));
    rom::Source source(dir.value, id, readFile("/pin"), record);
    check(source.id() == id && !source.firstStage().empty(), "approved ROM");
    check(!chmod("/stage", 0755), "stage mode");
    try {
        rom::detail::staging("/stage");
        throw std::logic_error("public staging accepted");
    } catch (const std::invalid_argument&) {}
    check(!chmod("/stage", 0700), "private stage");
    auto tree = source.root("/stage");
    dprintf(2, "PASS pinned release and both Android init digests\n");
    check(access("/stage/system", F_OK) && errno == ENOENT, "staging leak");
    check(!move_mount(tree.value, "", AT_FDCWD, "/android", MOVE_MOUNT_F_EMPTY_PATH), "move tree");
    tree.reset();
    std::array<dev_t, rom::roles.size()> mounted{};
    for (size_t i = 0; i < mounted.size(); ++i) {
        const auto path = std::string("/android/") + rom::roles[i];
        struct stat st{};
        struct statvfs info{};
        constexpr auto wanted = ST_RDONLY | ST_NODEV | ST_NOSUID;
        check(!stat(path.c_str(), &st) && !statvfs(path.c_str(), &info) &&
              (info.f_flag & wanted) == wanted, "mount flags");
        for (size_t j = 0; j < i; ++j) check(st.st_dev != mounted[j], "missing submount");
        mounted[i] = st.st_dev;
        const auto prop = path + (i == 0 || i == 3 ? "/build.prop" : "/etc/build.prop");
        const auto data = readFile(prop);
        const auto expected = std::string("ro.") + rom::roles[i] + ".build.version.release=17\n";
        check(data.find(expected) != data.npos, "Android version");
        check(open((path + "/.write-test").c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600) < 0 &&
              errno == EROFS, "write exclusion");
        dprintf(2, "PASS %s dm-verity read-only Android 17\n", rom::roles[i]);
    }
    if (readFile("/proc/cmdline").find(" uke.gapps=1 ") != std::string::npos) {
        for (const char* name : {"PenguinSystemUI", "PenguinDex", "GoogleServicesFramework"})
            readPackage("system_ext", name);
        for (const char* name : {"Phonesky", "PrebuiltGmsCoreVic"}) readPackage("product", name);
    }
    check(!umount2("/android", UMOUNT_NOFOLLOW | MNT_DETACH), "teardown");
    for (auto dev : mounted) {
        const auto node = "/sys/dev/block/" + std::to_string(major(dev)) + ":" + std::to_string(minor(dev));
        for (unsigned i = 0; i < 200 && !access(node.c_str(), F_OK); ++i) usleep(10000);
        check(access(node.c_str(), F_OK) && errno == ENOENT, "leaked mapping");
    }
    for (unsigned i = 0; i < rom::roles.size(); ++i) {
        const auto node = "/sys/block/loop" + std::to_string(i) + "/loop/backing_file";
        for (unsigned t = 0; t < 200 && !access(node.c_str(), F_OK); ++t) usleep(10000);
        check(access(node.c_str(), F_OK) && errno == ENOENT, "leaked loop");
    }
    dprintf(2, "PASS detached root, ARM64 init read and all mappings retired\n");
}

int main() {
    if (getpid() != 1 || getuid() || mount("proc", "/proc", "proc", 0, nullptr)) return 2;
    try {
        check(readFile("/proc/cmdline").find(" uke.rom=fixture ") != std::string::npos, "VM guard");
        check(!mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) &&
              !mount("sysfs", "/sys", "sysfs", 0, nullptr) &&
              !mount("devtmpfs", "/dev", "devtmpfs", 0, nullptr), "filesystems");
        for (auto path : {"/dm-mod.ko", "/dm-bufio.ko", "/dm-verity.ko",
                          "/netfs.ko", "/9pnet.ko", "/9pnet_virtio.ko", "/9p.ko"}) {
            frames::Fd module(open(path, O_RDONLY | O_CLOEXEC));
            check(!syscall(SYS_finit_module, module.value, "", 0), path);
        }
        exercise(readFile("/layout"), readFile("/id"));
    } catch (const std::exception& e) {
        dprintf(2, "FAIL Android root %s\n", e.what());
    }
    reboot(RB_POWER_OFF);
    return 1;
}
