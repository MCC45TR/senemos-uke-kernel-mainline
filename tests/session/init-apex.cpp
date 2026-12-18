// SPDX-License-Identifier: MIT
// In-VM Bionic PID 1. The generated include supplies the PenguinOS
// hooks and mount functions. Supply only their framework dependencies.
#include "uke-hosted-dev.hpp"
#include "uke-hosted-apex.hpp"
#include "uke-hosted-first.hpp"
#include "uke-hosted-policy.hpp"
#include <sched.h>
#include <sys/wait.h>
#include <ios>
#include <string>
#include "observer/BinderObserverConfig.h"

static void require(bool ok, const char* operation) {
    if (ok) return;
    dprintf(2, "FAIL mount test %s (%d)\n", operation, errno);
    _exit(120);
}
namespace android::base {
struct unique_fd {
    int fd = -1;
    void reset(int replacement) {
        if (fd >= 0) close(fd);
        fd = replacement;
    }
    int get() const { return fd; }
};
static bool Readlink(const char* path, std::string* value) {
    char buffer[128];
    auto n = readlink(path, buffer, sizeof(buffer));
    if (n <= 0 || size_t(n) == sizeof(buffer)) return false;
    value->assign(buffer, n);
    return true;
}
}
namespace com::android::apex::flags {
constexpr bool mount_before_data() { return false; }
}
struct Log {
    bool fatal;
    template<class T> Log& operator<<(const T&) { return *this; }
    ~Log() { require(!fatal, "fatal Android mount error"); }
};
#define LOG(level) Log{false}
#define PLOG(level) Log{!strcmp(#level, "FATAL")}
static bool NeedsTwoMountNamespaces() { return true; }
static bool mkdir_recursive(const char* path, mode_t mode) {
    return !mkdir(path, mode) || errno == EEXIST;
}
[[maybe_unused]] static void SetProperty(const char*, const char*) { _exit(121); }
#include "init-mounts.inc"

using uke::session::hosted::Bootstrap;
using uke::session::hosted::FirstStage;
static constexpr int executable = 47;
static constexpr auto marker = "UKE_BOOTSTRAP_APEX";
static constexpr auto inventory = "/apex/apex-info-list.xml";
static constexpr auto factory = "/bootstrap-apex/apex-info-list.xml";

// Mirror the two linker directories in rootdir/init.rc and exercise
// the real binary before and after changing mount namespaces.
static void linkerViews() {
    for (const char* dir : {"/linkerconfig/bootstrap", "/linkerconfig/default"}) {
        require(!mkdir(dir, 0755), "linker directory");
        int parent = open(dir, O_DIRECTORY | O_PATH | O_CLOEXEC);
        int fd = openat(parent, "ld.config.txt", O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
        require(fd >= 0 && !close(parent) && write(fd, "#", 1) == 1 && !close(fd),
                "empty linker configuration");
    }
    require(!mount("/linkerconfig/bootstrap", "/linkerconfig", nullptr, MS_BIND | MS_REC, nullptr),
            "bootstrap linker directory");
    pid_t child = fork();
    require(child >= 0, "fork linkerconfig");
    if (!child) {
        constexpr auto binary = "/apex/com.android.runtime/bin/linkerconfig";
        execl(binary, binary, "--target", "/linkerconfig", nullptr);
        _exit(126);
    }
    int status{};
    require(waitpid(child, &status, 0) == child && !status, "run ROM linkerconfig");
    constexpr auto path = "/linkerconfig/ld.config.txt";
    struct stat before{}, after{};
    require(!stat(path, &before) && before.st_size > 1, "populated bootstrap config");
    require(!setns(default_ns_fd.get(), CLONE_NEWNS) && access(inventory, F_OK) &&
            errno == ENOENT && !access(factory, R_OK), "post-data view");
    require(!mount("/linkerconfig/default", "/linkerconfig", nullptr, MS_BIND | MS_REC, nullptr) &&
            !stat(path, &after) && after.st_size == 1 && before.st_ino != after.st_ino,
            "independent default config");
    require(!setns(bootstrap_ns_fd.get(), CLONE_NEWNS) && !access(inventory, R_OK) &&
            !stat(path, &after) && after.st_size == before.st_size && after.st_ino == before.st_ino,
            "return to bootstrap view");
    dprintf(2, "PASS distinct linker configurations, bootstrap %lld bytes\n",
            static_cast<long long>(before.st_size));
}

static void standalone() {
    int original = open("/proc/self/ns/mnt", O_RDONLY | O_CLOEXEC);
    require(original >= 0 && !unshare(CLONE_NEWNS) &&
            !mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr), "test namespace");
    require(!SecondHook() && access(factory, F_OK) && errno == ENOENT &&
            access(inventory, F_OK) && errno == ENOENT, "standalone tmpfs");
    require(!setns(original, CLONE_NEWNS) && !chdir("/") && !access(factory, R_OK),
            "restore original namespace");
    close(original);
    dprintf(2, "PASS native init mount functions created empty APEX views\n");
}

namespace android {
class BinderObserverConfigTest {
public:
    static void verify(const std::string& id) {
        BinderObserverConfig::Environment env;
        auto [process, aidl, cpu] = BinderObserverConfig::getBootStableTokens(env);
        require(process == env.hashString8(id.substr(0, 18)) &&
                aidl == env.hashString8(id.substr(18)) &&
                cpu == env.hashString8(id.substr(9, 27)) &&
                BinderObserverConfig::createConfig() != nullptr, "Binder observer tokens");
    }
};
}

static void bootIdentity(bool first) {
    constexpr auto path = FirstStage::bootIdPath;
    char line[38]{};
    struct stat st{};
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    require(fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) &&
            (st.st_mode & 07777) == 0444 && !st.st_uid && !st.st_gid && st.st_nlink == 1 &&
            read(fd, line, sizeof(line)) == 37 && line[36] == '\n' && !close(fd),
            "private boot ID metadata");
    for (int pos = 0; pos < 36; ++pos) {
        bool dash = pos == 8 || pos == 13 || pos == 18 || pos == 23;
        require(line[pos] && (dash ? line[pos] == '-' :
                strchr("0123456789abcdef", line[pos]) != nullptr), "boot ID encoding");
    }
    require(line[14] == '4' && strchr("89ab", line[19]) &&
            open(path, O_WRONLY | O_CLOEXEC) < 0 && errno == EROFS &&
            !FirstStage::publishBootId() && errno == EEXIST &&
            access("/proc/sys/kernel/random/boot_id", F_OK) && errno == ENOENT,
            "boot ID is sealed and host ID is absent");
    line[36] = 0;
    android::BinderObserverConfigTest::verify(line);
    if (first) {
        require(!setenv("TEST_BOOT_ID", line, 1), "save guest ID");
    } else {
        require(getenv("TEST_BOOT_ID") && !strcmp(line, getenv("TEST_BOOT_ID")),
                "boot ID changed across exec");
        dprintf(2, "PASS Binder observer guest ID across exec %s\n", line);
    }
}

static void devices(bool first) {
    require(FirstStage::isolated() && FirstStage::binder(), "private Binder ABI");
    struct stat dev{}, proc{}, binder{};
    require(!stat("/dev", &dev) && !stat("/proc", &proc) && !stat("/dev/binder", &binder),
            "record device identities");
    char token[128];
    snprintf(token, sizeof(token), "%llu:%llu:%llu:%llu",
             static_cast<unsigned long long>(dev.st_dev), static_cast<unsigned long long>(proc.st_dev),
             static_cast<unsigned long long>(binder.st_dev), static_cast<unsigned long long>(binder.st_rdev));
    if (first) {
        require(!setenv("TEST_MOUNTS", token, 1), "record initial mounts");
        require(!symlink("/dev/null", FirstStage::bootIdPath) && !FirstStage::cleanDev() &&
                !FirstStage::publishBootId() && errno == EEXIST && !unlink(FirstStage::bootIdPath),
                "pre-existing boot ID alias refused");
        require(!mkdir("/dev/unexpected", 0700) && !FirstStage::cleanDev() &&
                !rmdir("/dev/unexpected"), "unknown device rejected");
        require(!unlink("/dev/binder") && !symlink("binderfs/hwbinder", "/dev/binder") &&
                !FirstStage::binder() && !unlink("/dev/binder") &&
                !symlink("binderfs/binder", "/dev/binder") && FirstStage::cleanDev(),
                "wrong Binder alias rejected");
    } else {
        bootIdentity(false);
        require(getenv("TEST_MOUNTS") && !strcmp(token, getenv("TEST_MOUNTS")),
                "private mounts survived");
        int master = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
        unsigned int index;
        require(master >= 0 && !ioctl(master, TIOCGPTN, &index) && !close(master),
                "private PTY");
        dprintf(2, "PASS private dev, proc, Binder and PTY across exec\n");
    }
}

int main(int argc, char** argv) {
    require(uke::session::hosted::sessionInit() && !getppid() && (argc == 2 || argc == 3) &&
            prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1, "isolated PID 1");
    if (!strcmp(argv[1], "selinux_setup")) {
        require(argc == 3 && !strcmp(argv[2], "--uke-hosted") && getenv(marker),
                "policy handoff");
        devices(false);
        require(Bootstrap().matchesPublished() && !uke::session::hosted::Policy::ready(),
                "expected valid mounts but no Android policy in VM");
        dprintf(2, "OBSERVED missing SELinux policy at hosted entry\n");
        PolicyHook(argv);
        return 122;
    }
    if (!strcmp(argv[1], "--uke-hosted")) {
        const bool policy = argc == 3 && !strcmp(argv[2], "policy");
        require(!getenv(marker) && !Bootstrap::publish(), "no endpoints");
        if (!policy) standalone();
        devices(true);
        umask(0);
        FirstHook(2, argv);
        bootIdentity(true);
        require(getenv(marker) && !Bootstrap::publish(), "publish once");
        for (int i = 48; i <= 51; ++i)
            require(fcntl(i, F_GETFD) < 0 && errno == EBADF, "endpoint closed");
        char next[] = "second_stage", gate[] = "selinux_setup";
        char* args[] = {argv[0], policy ? gate : next, policy ? argv[1] : nullptr, nullptr};
        syscall(__NR_execveat, executable, "", args, environ, AT_EMPTY_PATH);
        require(false, "second exec");
    }
    require(!strcmp(argv[1], "second_stage") && !close(executable) && getenv(marker),
            "second stage");
    devices(false);
    std::string token(getenv(marker));
    require(!Bootstrap().select(false), "single namespace refused");
    require(!unsetenv(marker) && !Bootstrap().select(true), "lost handoff refused");
    require(!setenv(marker, "bad", 1) && !Bootstrap().select(true), "wrong handoff refused");
    require(!setenv(marker, token.c_str(), 1) && SecondHook() && !getenv(marker),
            "hosted mount switch");
    require(!access(inventory, R_OK) && !access(factory, R_OK) &&
            bootstrap_ns_id != default_ns_id, "hosted namespace pair");
    linkerViews();
    require(!setenv(marker, token.c_str(), 1), "prepare mutation");
    Bootstrap changed;
    require(changed.select(true) && changed.attached(), "validate before mutation");
    require(!mount("tmpfs", "/apex/com.android.runtime", "tmpfs",
                   MS_NOSUID | MS_NOEXEC | MS_NODEV, "size=64k") && !changed.attached(),
            "covered runtime refused");
    dprintf(2, "PASS hosted init across exec, separate APEX views and invalid handoffs refused\n");
    return 0;
}
