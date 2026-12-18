// SPDX-License-Identifier: MIT
// Private PC fixture for the pinned ROM. Use its own ART, framework JNI
// registration and graphics libraries. There is no zygote or app process.
#include <jni.h>
#include <limits.h>
#include <stdlib.h>

extern "C" {
struct JniInvocationImpl;
JniInvocationImpl* JniInvocationCreate();
bool JniInvocationInit(JniInvocationImpl*, const char*);
jint registerFrameworkNatives(JNIEnv*);
}

static int run(JNIEnv* env, jint fd) {
    if (registerFrameworkNatives(env) < 0 || env->ExceptionCheck()) return 5;
#ifdef UKE_TEST_WINDOW_BINDER
    extern bool registerWindowBinder(JNIEnv*);
    if (!registerWindowBinder(env)) return 10;
#endif
    jclass peer = env->FindClass("org/senemos/session/CanvasPeer");
    if (!peer) return 6;
    jmethodID method = env->GetStaticMethodID(peer, "run", "(I)V");
    if (!method) return 7;
    env->CallStaticVoidMethod(peer, method, fd);
    return env->ExceptionCheck() ? 8 : 0;
}

int main(int argc, char** argv) {
    if (argc < 3 || argc > 18) return 2;
    char* end;
    long fd = strtol(argv[1], &end, 10);
    if (*end || fd < 3 || fd > INT_MAX) return 2;
    auto* invocation = JniInvocationCreate();
    if (!invocation || !JniInvocationInit(invocation, nullptr)) return 3;
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    JavaVMOption options[16]{};
    for (int i = 2; i < argc; ++i) options[i - 2].optionString = argv[i];
    JavaVMInitArgs args{JNI_VERSION_1_6, argc - 2, options, JNI_FALSE};
    if (JNI_CreateJavaVM(&vm, &env, &args) != JNI_OK) return 4;
    const int result = run(env, static_cast<jint>(fd));
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (vm->DestroyJavaVM() != JNI_OK) return 9;
    return result;
}
