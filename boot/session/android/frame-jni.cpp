// SPDX-License-Identifier: MIT
#include "../frames.hpp"
#include <jni.h>

using namespace uke::session::frames;

extern "C" JNIEXPORT jboolean JNICALL
Java_org_senemos_session_FrameStream_read(JNIEnv* env, jclass, jint fd, jlongArray fields) {
    Packet p;
    Fd image;
    if (!fields || env->GetArrayLength(fields) != 7 || !endpoint(fd) ||
        !receive(fd, p, image) || p.kind == Kind::pixels ||
        p.view > INT64_MAX || p.revision > INT64_MAX || p.serial > INT64_MAX) return JNI_FALSE;
    // Only configure (serial zero) and consumed (positive) carry no fd.
    const jlong values[] = {jlong(p.view), jlong(p.revision), jlong(p.serial),
                            p.width, p.height, p.dpi, p.milliHz};
    env->SetLongArrayRegion(fields, 0, 7, values);
    return !env->ExceptionCheck();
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
