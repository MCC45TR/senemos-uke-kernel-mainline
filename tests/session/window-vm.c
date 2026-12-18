// SPDX-License-Identifier: MIT
// PID 1 in a diskless ARM64 test VM. Never included in a boot product.
#define _GNU_SOURCE
#include <fcntl.h>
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

static pid_t launch(char mode, uid_t uid, int ready);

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
    int pair = access("/system/bin/window-test", X_OK) == 0;
    int ready[2] = {-1, -1};
    if (pair && (pipe2(ready, O_CLOEXEC | O_NONBLOCK) ||
            chown("/dev/binder", 10002, 1000) || chmod("/dev/binder", 0660) ||
            chown(addr.sun_path, 10002, 1000) || chmod(addr.sun_path, 0660))) fail("guest IDs");
    pid_t server = launch(pair ? 's' : 'g', pair ? 10002 : 0, ready[1]);
    if (pair) close(ready[1]);
    pid_t client = -1;
    int seen = 0, status;
    for (;;) {
        ssize_t size;
        while ((size = recv(logger, line, sizeof line - 1, MSG_DONTWAIT)) > 0) {
            if (size < 14 || line[11] < 5 || line[11] > 7) continue;
            line[size] = 0;
            for (int i = 12; i < size - 1; i++) if (!line[i]) line[i] = ' ';
            dprintf(2, "%s\n", line + 12);
        }
        if (pair && client < 0 && read(ready[0], line, 1) == 1) {
            if (line[0] != 1) fail("readiness");
            close(ready[0]);
            client = launch('c', 1000, -1);
        }
        pid_t result = waitpid(-1, &status, WNOHANG);
        if (result < 0) fail("waitpid");
        if (result > 0 && (result == server || result == client)) {
            dprintf(2, "Android window %s status %d\n", result == server ? "server" : "client", status);
            if (status || (result == server && pair && client < 0)) break;
            if (++seen == 1 + pair) {
                dprintf(2, "Android window VM status 0\n");
                break;
            }
        }
        usleep(20000);
    }
    reboot(RB_POWER_OFF);
    return 1;
}

static pid_t launch(char mode, uid_t uid, int ready) {
    int input[2];
    if (pipe(input) || write(input[1], &mode, 1) != 1) fail("mode");
    close(input[1]);
    pid_t child = fork();
    if (child < 0) fail("fork");
    if (!child) {
        if (dup2(input[0], STDIN_FILENO) < 0) _exit(126);
        close(input[0]);
        if ((ready >= 0 && dup2(ready, 3) < 0) || setgid(uid) || setuid(uid)) _exit(125);
        char *env[] = {
            "ANDROID_ROOT=/system", "ANDROID_ART_ROOT=/apex/com.android.art",
            "ANDROID_DATA=/data", "ANDROID_I18N_ROOT=/apex/com.android.i18n",
            "ANDROID_TZDATA_ROOT=/apex/com.android.tzdata", "TZ=UTC",
            "TMPDIR=/tmp", "BOOTCLASSPATH=" BOOT_CP, NULL
        };
        char *args[] = {
            mode == 'g' ? "/system/bin/canvas-test" : "/system/bin/window-test",
            "3", "-Xint", "-Xms16m", "-Xmx256m",
            "-Xnorelocate", "-Xbootclasspath:" BOOT_CP,
            "-Djava.class.path=/data/local/tmp/classes.dex:/data/local/tmp/tests.dex",
            "-Djava.library.path=/data/local/tmp", NULL
        };
        execve(args[0], args, env);
        perror("canvas-test");
        _exit(127);
    }
    close(input[0]);
    return child;
}
