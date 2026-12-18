// SPDX-License-Identifier: MIT
// PID 1 in a diskless ARM64 test VM. Never included in a boot product.
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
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

static int host = -1, endpoint = -1, listener = -1;
static int decisions = -1;
static const char request[] = "/dev/uke-host/request";

static void setup_channel(void) {
    struct sockaddr_un name = { .sun_family = AF_UNIX, .sun_path = "/dev/uke-host/windows" };
    int pair[2];
    listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (mkdir("/dev/uke-host", 0750) || chown("/dev/uke-host", 0, 1000) ||
            bind(listener, (struct sockaddr *)&name, sizeof name) || chmod(name.sun_path, 0622) ||
            listen(listener, 1) || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair))
        fail("window mount");
    host = pair[0];
    endpoint = pair[1];
    int file = open(request, O_CREAT | O_EXCL | O_WRONLY, 0644);
    uint32_t old[4] = {0x34574b55, 0, 16, 0};
    if (file < 0 || fchmod(file, 0644) || write(file, old, sizeof old) != sizeof old ||
            close(file)) fail("window request");
}

static void signal_client(unsigned attempt) {
    uint32_t ticket[4] = {0x34574b55, 0, 16 + attempt, 0};
    int file = open(request, O_WRONLY | O_TRUNC);
    if (file < 0 || write(file, ticket, sizeof ticket) != sizeof ticket || close(file))
        fail("window signal");
}

static int first = -1, first_control = -1;
static void transfer(pid_t client, unsigned attempt) {
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return;
    struct ucred peer;
    socklen_t size = sizeof peer;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) ||
            peer.uid != 1000 || peer.pid != client) fail("wrong window recipient");
    uint32_t ticket[4] = {0x34574b55, 0, 16 + attempt, 0};
    uint32_t echo[4];
    if (recv(fd, echo, sizeof echo, MSG_TRUNC) != sizeof echo ||
            memcmp(echo, ticket, sizeof ticket)) fail("window request echo");
    struct iovec data = {ticket, sizeof ticket};
    union { struct cmsghdr header; char bytes[CMSG_SPACE(sizeof(int))]; } control = {0};
    struct msghdr message = {.msg_iov = &data, .msg_iovlen = 1,
        .msg_control = control.bytes, .msg_controllen = sizeof control.bytes};
    struct cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    int offer = endpoint;
    if (attempt == 1) {
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) fail("first endpoint");
        first = pair[0];
        offer = pair[1];
    }
    memcpy(CMSG_DATA(header), &offer, sizeof offer);
    if (sendmsg(fd, &message, MSG_NOSIGNAL) != sizeof ticket) fail("window ticket");
    close(offer);
    if (attempt == 1) {
        first_control = fd;
        return;
    }
    decisions = fd;
    close(listener);
    listener = -1;
}

static void respond(void) {
    static const uint32_t expected[][3] = {{1,1,5}, {2,1,5}, {1,2,1}, {1,3,1}, {1,4,9}, {2,4,9}};
    static unsigned step;
    uint32_t data[4];
    ssize_t n = recv(decisions, data, sizeof data, MSG_DONTWAIT | MSG_TRUNC);
    if (n < 0) return;
    if (!n) {
        if (step != 6) fail("early decision EOF");
        close(decisions);
        decisions = -1;
        return;
    }
    if (n != sizeof data || data[0] != 0x31444b55 || step >= 6 ||
            memcmp(&data[1], expected[step], sizeof expected[0])) fail("unexpected question");
    if (++step < 3 || step > 4) return;
    if (step == 3) {
        uint32_t late[4] = {0x31444b55, 4, 1, 5};
        if (send(decisions, late, sizeof late, MSG_NOSIGNAL) != sizeof late) fail("late response");
    }
    data[1] = step == 3 ? 3 : 4;
    if (send(decisions, data, sizeof data, MSG_NOSIGNAL) != sizeof data) fail("answer");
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
    int pair = access("/system/bin/window-test", X_OK) == 0;
    int ready[2] = {-1, -1};
    if (pair && (pipe2(ready, O_CLOEXEC | O_NONBLOCK) ||
            chown("/dev/binder", 10002, 1000) || chmod("/dev/binder", 0660) ||
            chown(addr.sun_path, 10002, 1000) || chmod(addr.sun_path, 0660))) fail("guest IDs");
    pid_t server = launch(pair ? 's' : 'g', pair ? 10002 : 0, ready[1]);
    if (pair) close(ready[1]);
    pid_t client = -1;
    int seen = 0, status, notified = 0;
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
            setup_channel();
            if (pipe2(ready, O_CLOEXEC | O_NONBLOCK) || unshare(CLONE_NEWPID)) fail("client namespace");
            client = launch('c', 1000, ready[1]);
            close(ready[1]);
            close(host);
        }
        if (client > 0 && notified < 2 && read(ready[0], line, 1) == 1) {
            if (line[0] != 2 + notified) fail("window worker");
            if (notified) {
                if (recv(first, line, 1, MSG_DONTWAIT | MSG_TRUNC) != 1 || line[0] != 1 ||
                        recv(first, line, 1, MSG_DONTWAIT) != 0 ||
                        recv(first_control, line, 1, MSG_DONTWAIT) != 0) fail("first grant teardown");
                close(first);
                close(first_control);
                first_control = -1;
                close(ready[0]);
            }
            signal_client(++notified);
        }
        if (notified && listener >= 0 && first_control < 0) transfer(client, notified);
        if (decisions >= 0) respond();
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
        if (mode == 'c' && dup2(host, 4) < 0) _exit(124);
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
