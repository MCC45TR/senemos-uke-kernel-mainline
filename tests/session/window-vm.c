// SPDX-License-Identifier: MIT
// PID 1 in a diskless ARM64 test VM. Never included in a boot product.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void fail(const char *operation) {
    perror(operation);
    reboot(RB_POWER_OFF);
    _exit(1);
}

int main(void) {
    if (getpid() != 1) return 2;
    if (mount("proc", "/proc", "proc", 0, NULL)) return 3;
    char line[4096];
    FILE *cmd = fopen("/proc/cmdline", "r");
    if (!cmd || !fgets(line, sizeof line, cmd) || !strstr(line, " uke.window=guest")) return 4;
    fclose(cmd);
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) ||
            mount("sysfs", "/sys", "sysfs", 0, NULL)) fail("guest filesystems");
    if (access("/dev/binder", F_OK)) {
        if (mkdir("/dev/binderfs", 0755) ||
                mount("binder", "/dev/binderfs", "binder", 0, NULL) ||
                symlink("binderfs/binder", "/dev/binder")) fail("binderfs");
    }
    struct stat node;
    if (stat("/dev/binder", &node) || !S_ISCHR(node.st_mode)) fail("binder");
    FILE *props = fopen("/dev/__properties__", "wx");
    if (!props || fclose(props) || mount("/abi", "/dev/__properties__", NULL, MS_BIND, NULL) ||
            mount(NULL, "/dev/__properties__", NULL, MS_BIND | MS_REMOUNT | MS_RDONLY, NULL))
        fail("properties");
    int logger = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un addr = { .sun_family = AF_UNIX, .sun_path = "/dev/socket/logdw" };
    if (mkdir("/dev/socket", 0755) || bind(logger, (struct sockaddr *)&addr, sizeof addr))
        fail("logger");
    int input[2];
    if (pipe(input) || write(input[1], "g", 1) != 1) fail("mode");
    close(input[1]);
    pid_t child = fork();
    if (child < 0) fail("fork");
    if (!child) {
        if (dup2(input[0], STDIN_FILENO) < 0) _exit(126);
        close(input[0]);
        char *env[] = {
            "ANDROID_ROOT=/system", "ANDROID_ART_ROOT=/apex/com.android.art",
            "ANDROID_DATA=/data", "ANDROID_I18N_ROOT=/apex/com.android.i18n",
            "ANDROID_TZDATA_ROOT=/apex/com.android.tzdata", "TZ=UTC",
            "TMPDIR=/tmp", "BOOTCLASSPATH=" BOOT_CP, NULL
        };
        char *args[] = {
            "/system/bin/canvas-test", "3", "-Xint", "-Xms16m", "-Xmx256m",
            "-Xnorelocate", "-Xbootclasspath:" BOOT_CP,
            "-Djava.class.path=/data/local/tmp/classes.dex:/data/local/tmp/tests.dex",
            "-Djava.library.path=/data/local/tmp", NULL
        };
        execve(args[0], args, env);
        perror("canvas-test");
        _exit(127);
    }
    close(input[0]);
    int status;
    for (;;) {
        ssize_t size;
        while ((size = recv(logger, line, sizeof line - 1, MSG_DONTWAIT)) > 0) {
            if (size < 14 || line[11] < 5 || line[11] > 7) continue;
            line[size] = 0;
            for (int i = 12; i < size - 1; i++) if (!line[i]) line[i] = ' ';
            dprintf(2, "%s\n", line + 12);
        }
        pid_t result = waitpid(child, &status, WNOHANG);
        if (result == child) break;
        if (result < 0) fail("waitpid");
        usleep(20000);
    }
    dprintf(2, "Android window VM status %d\n", status);
    reboot(RB_POWER_OFF);
    return 1;
}
