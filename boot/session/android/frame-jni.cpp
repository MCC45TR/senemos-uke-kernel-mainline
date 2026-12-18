// SPDX-License-Identifier: MIT
#include "../frames.hpp"
#include "../control.hpp"
#include "../contacts.hpp"
#include <jni.h>

using namespace uke::session::frames;

namespace ctl = uke::session::control;

extern "C" JNIEXPORT jboolean JNICALL
Java_org_senemos_session_SessionLink_send(JNIEnv*, jclass, jint fd, jint action, jlong view,
                                        jint request, jint task) {
    const auto kind = static_cast<ctl::Action>(action);
    if (!endpoint(fd) || (kind != ctl::Action::windows && kind != ctl::Action::outputs &&
        kind != ctl::Action::mappedOutputs && kind != ctl::Action::open &&
        kind != ctl::Action::bound && kind != ctl::Action::finished))
        return JNI_FALSE;
    return sendPacket(fd, ctl::message(kind, view, request, task));
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_senemos_session_SessionLink_recv(JNIEnv* env, jclass, jint fd, jlongArray fields) {
    ctl::Command p;
    Fd guest;
    if (!fields || env->GetArrayLength(fields) != 4 || !endpoint(fd) ||
        !receive(fd, p, guest) || (!p.descriptor() &&
        p.action != ctl::Action::closeRequest && p.action != ctl::Action::retired &&
        p.action != ctl::Action::start) ||
        (p.descriptor() && !endpoint(guest.value))) return JNI_FALSE;
    const jlong data[] = {jlong(p.action), jlong(p.view), p.request, guest.value};
    env->SetLongArrayRegion(fields, 0, 4, data);
    if (env->ExceptionCheck()) return JNI_FALSE;
    guest.value = -1;
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_senemos_session_SessionLink_discard(JNIEnv*, jclass, jint fd) {
    if (fd >= 0) close(fd);
}

extern "C" JNIEXPORT jint JNICALL
Java_org_senemos_session_FrameStream_readPacket(JNIEnv* env, jclass, jint fd, jlongArray fields,
                                               jintArray contacts) {
    namespace touch = uke::session::contacts;
    Packet p;
    Fd image;
    if (!fields || env->GetArrayLength(fields) != 7 || !endpoint(fd)) return 0;
    // A single reader owns this seqpacket endpoint. Peek only the tag.
    uint32_t tag = 0;
    ssize_t n;
    do { n = recv(fd, &tag, sizeof(tag), MSG_PEEK | MSG_DONTWAIT); } while (n < 0 && errno == EINTR);
    if (n != sizeof(tag)) return 0;
    if (tag == touch::tag) {
        touch::Packet sample;
        jint words[84];
        static_assert(sizeof(words) == sizeof(sample.sample));
        if (!contacts || env->GetArrayLength(contacts) != 84 || !receive(fd, sample, image)) return 0;
        const jlong header[] = {jlong(sample.view), jlong(sample.revision), jlong(sample.serial)};
        memcpy(words, &sample.sample, sizeof(words));
        env->SetIntArrayRegion(contacts, 0, 84, words);
        if (env->ExceptionCheck()) return 0;
        env->SetLongArrayRegion(fields, 0, 3, header);
        return env->ExceptionCheck() ? 0 : 3;
    }
    if (!receive(fd, p, image) || p.kind == Kind::pixels ||
        p.view > INT64_MAX || p.revision > INT64_MAX || p.serial > INT64_MAX) return 0;
    // Only configure (serial zero) and consumed (positive) carry no fd.
    const jlong values[] = {jlong(p.view), jlong(p.revision), jlong(p.serial),
                            p.width, p.height, p.dpi, p.milliHz};
    env->SetLongArrayRegion(fields, 0, 7, values);
    return env->ExceptionCheck() ? 0 : (p.kind == Kind::configure ? 1 : 2);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_senemos_session_FrameStream_write(JNIEnv* env, jclass, jint fd, jlongArray fields,
                                            jlong serial, jobject bytes, jint stride) {
    if (!fields || env->GetArrayLength(fields) != 7 || !bytes || stride <= 0 ||
        serial <= 0 || !endpoint(fd)) return JNI_FALSE;
    jlong v[7];
    env->GetLongArrayRegion(fields, 0, 7, v);
    if (env->ExceptionCheck() || v[0] <= 0 || v[1] <= 0 || v[2] != 0) return JNI_FALSE;
    for (int i = 3; i < 7; ++i) if (v[i] <= 0 || v[i] > INT32_MAX) return JNI_FALSE;
    Packet p;
    p.kind = Kind::pixels;
    p.view = v[0];
    p.revision = v[1];
    p.serial = serial;
    p.width = v[3];
    p.height = v[4];
    p.dpi = v[5];
    p.milliHz = v[6];
    const auto* data = static_cast<const uint8_t*>(env->GetDirectBufferAddress(bytes));
    const auto size = env->GetDirectBufferCapacity(bytes);
    return size > 0 && publish(fd, p, data, size_t(size), stride);
}
