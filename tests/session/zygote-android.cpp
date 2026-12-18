// SPDX-License-Identifier: MIT
// ARM64 Bionic parent and child in the private zygote.sh fixture only.
#include "../../boot/session/android/zygote-server.hpp"
#include "../../boot/session/android/hosted-dev.hpp"
#include <stdio.h>
#include <stdlib.h>

#define BOOT_PATH "/apex/com.android.art/javalib/core-oj.jar:/apex/com.android.art/javalib/core-libart.jar:" \
    "/apex/com.android.art/javalib/okhttp.jar:/apex/com.android.art/javalib/bouncycastle.jar:" \
    "/apex/com.android.art/javalib/apache-xml.jar:/apex/com.android.i18n/javalib/core-icu4j.jar:" \
    "/apex/com.android.conscrypt/javalib/conscrypt.jar:/system/framework/framework.jar:" \
    "/system/framework/framework-graphics.jar:/system/framework/framework-location.jar:" \
    "/system/framework/ext.jar:/system/framework/telephony-common.jar:/system/framework/voip-common.jar:" \
    "/system/framework/ims-common.jar:/system/framework/framework-ondeviceintelligence-platform.jar:" \
    "/system/framework/WfdCommon.jar"

int main(int argc, char** argv) {
    if (argc != 2 || getpid() != 1 || getuid() || getgid()) return 1;
    const int notify = atoi(argv[1]);
    if (notify < 3 || !uke::session::hosted::attachBootFiles()) {
        perror("Android mount handoff");
        return 7;
    }
    if (open("/dev/uke-host/request", O_WRONLY | O_CLOEXEC) >= 0 || errno != EROFS) return 8;
    const pid_t parent = fork();
    if (parent < 0) return 9;
    if (parent) {
        char stop;
        return read(notify, &stop, 1) == 1 && stop == 'Q' ? 0 : 10;
    }
    close(notify);
    int done[2];
    if (pipe(done)) return 2;
    const pid_t child = fork();
    if (child < 0) return 3;
    if (!child) {
        close(done[0]);
        if (setresgid(1000, 1000, 1000) || setresuid(1000, 1000, 1000) ||
                write(done[1], "R", 1) != 1) _exit(4);
        close(done[1]);
        const char* env[] = {
            "ANDROID_ROOT=/system", "ANDROID_ART_ROOT=/apex/com.android.art",
            "ANDROID_DATA=/data", "ANDROID_I18N_ROOT=/apex/com.android.i18n",
            "ANDROID_TZDATA_ROOT=/apex/com.android.tzdata", "TMPDIR=/tmp", "TZ=UTC",
            "BOOTCLASSPATH=" BOOT_PATH, nullptr
        };
        execle("/qemu", "/qemu", "/system/bin/canvas-test", "3", "-Xint", "-Xms16m",
               "-Xmx256m", "-Xnorelocate", "-Xbootclasspath:" BOOT_PATH,
               "-Djava.class.path=/data/local/tmp/classes.dex:/data/local/tmp/tests.dex",
               "-Djava.library.path=/data/local/tmp", nullptr, env);
        _exit(6);
    }
    close(done[1]);
    char status;
    if (read(done[0], &status, 1) != 1 || status != 'R' ||
            !uke::session::reportSystemServer(child)) return 5;
    for (;;) pause();
}
