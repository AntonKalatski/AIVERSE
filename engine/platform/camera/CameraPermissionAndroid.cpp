// Android: CAMERA is a runtime ("dangerous") permission. AiverseActivity.cameraPermission() reports the
// state (0 unknown, 1 asking, 2 granted, 3 denied) and requestCamera() shows the system dialog; the manifest
// entry comes from aiversebuild when game.json has "camera". JNI on the game thread; exceptions are cleared.
#include "engine/platform/CameraPermission.h"

#include <jni.h>

namespace aiverse::platform::detail {
JNIEnv* androidGameThreadEnv();   // PlatformAndroid.cpp
jobject androidActivity();
} // namespace aiverse::platform::detail

namespace aiverse::platform::camera {
namespace {
template <class F> bool call(const char* name, const char* sig, F&& invoke) {
    JNIEnv* env = platform::detail::androidGameThreadEnv();
    jobject act = platform::detail::androidActivity();
    if (!env || !act) return false;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, name, sig);
    if (m) invoke(env, act, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return m != nullptr;
}
} // namespace

Permission permission() {
    jint state = 0;
    if (!call("cameraPermission", "()I", [&](JNIEnv* env, jobject act, jmethodID m) { state = env->CallIntMethod(act, m); }))
        return Permission::Denied;   // an old template without the method: no manifest entry either
    switch (state) {
    case 1: return Permission::Asking;
    case 2: return Permission::Granted;
    case 3: return Permission::Denied;
    default: return Permission::Unknown;
    }
}

void request() {
    call("requestCamera", "()V", [](JNIEnv* env, jobject act, jmethodID m) { env->CallVoidMethod(act, m); });
}
} // namespace aiverse::platform::camera
