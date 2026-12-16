// SPDX-License-Identifier: MIT
#include <jni.h>
#include <poll.h>

extern "C" JNIEXPORT jboolean JNICALL
Java_org_senemos_session_FramePeer_pending(JNIEnv*, jclass, jint fd) {
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, 5000) == 1 && (p.revents & POLLIN);
}
