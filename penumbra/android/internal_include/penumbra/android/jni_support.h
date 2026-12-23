#ifndef PENUMBRA_ANDROID_JNI_SUPPORT_H_
#define PENUMBRA_ANDROID_JNI_SUPPORT_H_

#include <jni.h>

#include <cstdint>

#include "absl/status/status.h"

namespace penumbra::android::jni {

inline constexpr jint kLocalReferences = 16;

struct ThreadAttachment {
  JavaVM* vm = nullptr;

  ThreadAttachment() = default;
  ThreadAttachment(const ThreadAttachment&) = delete;
  ThreadAttachment& operator=(const ThreadAttachment&) = delete;
  ~ThreadAttachment() {
    if (vm != nullptr) {
      vm->DetachCurrentThread();
    }
  }
};

inline JNIEnv* AttachedEnv(JavaVM* vm) {
  void* current = nullptr;
  if (vm->GetEnv(&current, JNI_VERSION_1_6) == JNI_OK) {
    return static_cast<JNIEnv*>(current);
  }
  thread_local ThreadAttachment attachment;
  JNIEnv* env = nullptr;
  if (vm->AttachCurrentThreadAsDaemon(&env, nullptr) != JNI_OK) {
    return nullptr;
  }
  attachment.vm = vm;
  return env;
}

class LocalFrame {
 public:
  explicit LocalFrame(JavaVM* vm) : env_(AttachedEnv(vm)) {
    if (env_ != nullptr && env_->PushLocalFrame(kLocalReferences) != JNI_OK) {
      env_->ExceptionClear();
      env_ = nullptr;
    }
  }
  LocalFrame(const LocalFrame&) = delete;
  LocalFrame& operator=(const LocalFrame&) = delete;
  ~LocalFrame() {
    if (env_ != nullptr) {
      env_->PopLocalFrame(nullptr);
    }
  }

  [[nodiscard]] JNIEnv* env() const { return env_; }

 private:
  JNIEnv* env_;
};

inline absl::Status Detached() {
  return absl::InternalError("cannot attach the thread to the Java VM");
}

inline bool Threw(JNIEnv* env) {
  if (env->ExceptionCheck() == JNI_FALSE) {
    return false;
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return true;
}

inline jclass GlobalClass(JNIEnv* env, const char* name) {
  jclass local = env->FindClass(name);
  if (Threw(env) || local == nullptr) {
    return nullptr;
  }
  auto* global = static_cast<jclass>(env->NewGlobalRef(local));
  env->DeleteLocalRef(local);
  return global;
}

inline JNINativeMethod Native(const char* name, const char* signature,
                              void* function) {
  return {.name = name, .signature = signature, .fnPtr = function};
}

inline jlong HandleOf(const void* pointer) {
  return static_cast<jlong>(reinterpret_cast<uintptr_t>(pointer));
}

}

#endif
