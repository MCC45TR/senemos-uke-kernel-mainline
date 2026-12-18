// SPDX-License-Identifier: MIT
// ARM64 Bionic parent and child in the private zygote.sh fixture only.
#include "../../boot/session/android/zygote-server.hpp"
#include <stdlib.h>

int main(int argc, char** argv) {
    if (argc != 2 || getppid() != 1 || getuid() || getgid()) return 1;
    const int notify = atoi(argv[1]);
    int done[2];
    if (notify < 3 || pipe(done)) return 2;
    const pid_t child = fork();
    if (child < 0) return 3;
    if (!child) {
        close(notify);
        close(done[0]);
        if (setresgid(1000, 1000, 1000) || setresuid(1000, 1000, 1000) ||
                write(done[1], "R", 1) != 1) _exit(4);
        for (;;) pause();
    }
    close(done[1]);
    char status;
    if (read(done[0], &status, 1) != 1 || status != 'R' ||
            !uke::session::reportSystemServer(child) ||
            write(notify, "Z", 1) != 1) return 5;
    for (;;) pause();
}
