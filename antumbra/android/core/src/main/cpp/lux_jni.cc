#include <jni.h>

#include "jni_runtime.h"
#ifdef LUX_ANDROID_PORT
#include "penumbra/android/java_runtime.h"
#endif

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
    return JNI_ERR;
  }
#ifdef LUX_ANDROID_PORT
  penumbra::android::InstallJavaVm(vm);
#endif
  if (!antumbra::android::InitialiseRuntime(vm, env) ||
      !antumbra::android::RegisterPlayerBindings(env) ||
      !antumbra::android::RegisterTrackBindings(env) ||
      !antumbra::android::RegisterAdBindings(env) ||
      !antumbra::android::RegisterAdTimeMappingBindings(env) ||
      !antumbra::android::RegisterSignalBindings(env) ||
      !antumbra::android::RegisterUiBindings(env)) {
    if (env->ExceptionCheck()) {
      env->ExceptionDescribe();
      env->ExceptionClear();
    }
    return JNI_ERR;
  }
  return JNI_VERSION_1_6;
}
