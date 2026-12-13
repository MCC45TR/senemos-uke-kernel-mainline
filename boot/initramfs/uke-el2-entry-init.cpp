// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string_view>
#include <sys/klog.h>
#include <sys/mount.h>
#include <unistd.h>
#ifdef UKE_EL2_QUERY_INITRAMFS
#include <glob.h>
#endif

static void report_file(FILE *output, const char *name, const char *path)
{
    char value[128];
    FILE *file = std::fopen(path, "r");
    const char *result = file && std::fgets(value, sizeof(value), file) ? value : "unknown";
    auto line = std::string_view(result);
    line = line.substr(0, line.find('\n'));
    std::fprintf(output, "UKE_EL2_INITRAMFS %s=%.*s\n", name,
                 static_cast<int>(line.size()), line.data());
    if (file)
        std::fclose(file);
}

static void report_entries(FILE *output)
{
    constexpr int read_all = 3;
    constexpr int size_buffer = 10;
    constexpr int limit = 8 * 1024 * 1024;
    const int size = klogctl(size_buffer, nullptr, 0);
    if (size <= 0 || size > limit) {
        std::fputs("UKE_EL2_INITRAMFS trace=unavailable\n", output);
        return;
    }
    auto *buffer = static_cast<char *>(std::malloc(size));
    const int bytes = buffer ? klogctl(read_all, buffer, size) : -1;
    unsigned records = 0;
    unsigned summaries = 0;
    if (bytes > 0) {
        const auto messages = std::string_view(buffer, bytes);
        for (size_t offset = 0; offset < messages.size();) {
            const size_t end = messages.find('\n', offset);
            if (end == messages.npos)
                break;
            auto line = messages.substr(offset, end - offset);
            offset = end + 1;
            // SYSLOG_ACTION_READ_ALL prefixes records with priority and timestamp.
            const size_t priority = line.find('>');
            if (!line.empty() && line.front() == '<' && priority != line.npos)
                line.remove_prefix(priority + 1);
            const size_t stamp = line.find("] ");
            if (!line.empty() && line.front() == '[' && stamp != line.npos)
                line.remove_prefix(stamp + 2);
            if (line.starts_with("UKE_EL_ENTRY") && summaries == 0 && records++ < 9)
                std::fprintf(output, "%.*s\n", static_cast<int>(line.size()), line.data());
            if ((line.starts_with("CPU: All CPU(s) started") ||
                 line.starts_with("CPU: CPUs started in inconsistent modes")) && summaries++ < 2)
                std::fprintf(output, "%.*s\n", static_cast<int>(line.size()), line.data());
        }
    }
    std::free(buffer);
    std::fprintf(output, "UKE_EL2_INITRAMFS trace=%s entry_records=%u\n",
                 bytes > 0 ? "snapshot" : "unavailable", records);
}

#ifdef UKE_EL2_QUERY_INITRAMFS
static void report_query(FILE *output, const char *pattern)
{
    glob_t paths{};
    const int result = glob(pattern, GLOB_NOSORT, nullptr, &paths);
    FILE *snapshot = result == 0 && paths.gl_pathc == 1 ? std::fopen(paths.gl_pathv[0], "r") : nullptr;
    globfree(&paths);
    if (!snapshot) {
        std::fputs("UKE_EL2_INITRAMFS query_snapshot=unavailable\n", output);
        return;
    }

    char data[512];
    const auto size = std::fread(data, 1, sizeof(data), snapshot);
    const bool complete = std::feof(snapshot) && !std::ferror(snapshot);
    std::fclose(snapshot);
    const std::string_view message(data, size);
    if (!complete || message.find('\0') != message.npos || !message.ends_with('\n') ||
        !message.starts_with("mode=query-only\nphase=qcom-scm-probe\ntarget=0x02000121\n") ||
        message.find("\nexit_requested=0\n") == message.npos) {
        std::fputs("UKE_EL2_INITRAMFS query_snapshot=invalid\n", output);
        return;
    }
    std::fputs("UKE_EL2_INITRAMFS query_snapshot=read\n", output);
    std::fwrite(data, 1, size, output);
}
#endif

int main()
{
    if (getpid() != 1) {
        std::fputs("UKE_EL2_INITRAMFS stage=not-pid1\n", stderr);
        return 64;
    }

    mount("proc", "/proc", "proc", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr);
    mount("sysfs", "/sys", "sysfs", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr);
    FILE *screen = nullptr;
    if (access("/sys/class/graphics/fb0", F_OK) == 0) {
        const int tty = open("/dev/tty0", O_WRONLY | O_NOCTTY | O_CLOEXEC);
        if (tty >= 0) {
            screen = fdopen(tty, "w");
            if (!screen)
                close(tty);
        }
    }
    FILE *output = screen ? screen : stdout;
    std::fprintf(output, "UKE_EL2_INITRAMFS version=1 output=%s\n", screen ? "tty0" : "console");
    report_file(output, "kernel", "/proc/sys/kernel/osrelease");
    report_file(output, "boot_id", "/proc/sys/kernel/random/boot_id");
    report_file(output, "online", "/sys/devices/system/cpu/online");
    report_entries(output);
#ifdef UKE_EL2_QUERY_INITRAMFS
    report_query(output, "/sys/bus/platform/drivers/qcom_scm/*/uke_el2_query");
#endif
    std::fflush(output);
    for (;;)
        pause();
}
