// SPDX-License-Identifier: MIT
// Private diskless VM only. Bootstrap a pair of ART processes before
// ActivityManager exists. The context object only returns a Messenger.
#include <jni.h>
#include <binder/Binder.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <poll.h>
#include <unistd.h>
#include "../../boot/session/control.hpp"

namespace android {
sp<IBinder> ibinderForJavaObject(JNIEnv*, jobject);
jobject javaObjectForIBinder(JNIEnv*, const sp<IBinder>&);
}

static jboolean publish(JNIEnv* env, jclass, jobject object) {
    const auto binder = android::ibinderForJavaObject(env, object);
    if (!binder || !binder->localBinder()) return JNI_FALSE;
    auto local = android::sp<android::BBinder>::fromExisting(binder->localBinder());
    if (!android::ProcessState::self()->becomeContextManager()) return JNI_FALSE;
    android::IPCThreadState::self()->setTheContextObject(local);
    return JNI_TRUE;
}

static jobject lookup(JNIEnv* env, jclass) {
    const auto handle = android::ProcessState::self()->getContextObject(nullptr);
    return android::javaObjectForIBinder(env, handle);
}

static void serve(JNIEnv*, jclass) {
    // Join from a Java thread already attached to the standalone ART runtime.
    android::IPCThreadState::self()->joinThreadPool();
}

// Stand in for the compositor using its wire format. Check an actual
// sealed frame from the Android process before asking to close the task.
static bool readable(int fd) {
    pollfd watch{fd, POLLIN, 0};
    return poll(&watch, 1, 10000) == 1 && (watch.revents & POLLIN);
}

static jboolean exchange(JNIEnv*, jclass, jint fd, jboolean retire) {
    using namespace uke::session::frames;
    using namespace uke::session::control;
    auto expect = [fd](Command expected) {
        Command cmd;
        Fd extra;
        return readable(fd) && receive(fd, cmd, extra) && cmd.action == expected.action &&
                cmd.view == expected.view && cmd.request == expected.request && cmd.task == expected.task;
    };
    constexpr uint64_t view = 17;
    if (retire) return expect(message(Action::finished, view, 1)) &&
            sendPacket(fd, message(Action::retired, view, 1));
    if (!expect(message(Action::windows)) || !expect(message(Action::open, 0, 1))) return false;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return false;
    Fd host(pair[0]), guest(pair[1]), pixels;
    Packet route, frame;
    route.view = view;
    route.revision = 1;
    route.width = 4;
    route.height = 2;
    route.dpi = 160;
    route.milliHz = 60000;
    if (!sendPacket(host.value, route) ||
            !sendPacket(fd, message(Action::offer, view, 1), guest.value)) return false;
    guest.reset();
    if (!expect(message(Action::bound, view, 1, 91)) ||
            !sendPacket(fd, message(Action::start, view, 1)) ||
            !readable(host.value) || !receive(host.value, frame, pixels) ||
            !frame.sameRoute(route) || frame.kind != Kind::pixels || frame.serial != 1 ||
            !immutable(pixels.value, frame.bytes())) return false;
    uint32_t data[8];
    if (read(pixels.value, data, sizeof data) != sizeof data) return false;
    for (auto color : data) if (color != 0xff61a3c8u) return false;
    frame.kind = Kind::consumed;
    return sendPacket(host.value, frame) && sendPacket(fd, message(Action::closeRequest, view, 1));
}

static void finish(JNIEnv*, jclass, jint status) {
    // An Android process with a permanent Binder worker exits as a unit.
    _exit(status);
}

bool registerWindowBinder(JNIEnv* env) {
    jclass peer = env->FindClass("org/senemos/session/BinderPeer");
    if (!peer) return false;
    static const JNINativeMethod methods[] = {
        {"publish", "(Landroid/os/IBinder;)Z", reinterpret_cast<void*>(publish)},
        {"lookup", "()Landroid/os/IBinder;", reinterpret_cast<void*>(lookup)},
        {"serve", "()V", reinterpret_cast<void*>(serve)},
        {"exchange", "(IZ)Z", reinterpret_cast<void*>(exchange)},
        {"finish", "(I)V", reinterpret_cast<void*>(finish)},
    };
    return env->RegisterNatives(peer, methods, sizeof methods / sizeof methods[0]) == JNI_OK;
}
