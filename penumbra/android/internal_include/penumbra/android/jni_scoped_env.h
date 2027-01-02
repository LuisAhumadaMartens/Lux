#ifndef PENUMBRA_ANDROID_JNI_SCOPED_ENV_H_
#define PENUMBRA_ANDROID_JNI_SCOPED_ENV_H_

#include <jni.h>

namespace penumbra::android {

class ScopedEnv {
 public:
  explicit ScopedEnv(JavaVM* vm) : vm_(vm) {
    void* current = nullptr;
    const jint state = vm_->GetEnv(&current, JNI_VERSION_1_6);
    if (state == JNI_OK) {
      env_ = static_cast<JNIEnv*>(current);
    } else if (state == JNI_EDETACHED &&
               vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
      attached_ = true;
    }
    if (env_ != nullptr && env_->PushLocalFrame(kLocalReferences) != JNI_OK) {
      env_->ExceptionClear();
      Detach();
      env_ = nullptr;
    }
  }
  ScopedEnv(const ScopedEnv&) = delete;
  ScopedEnv& operator=(const ScopedEnv&) = delete;
  ~ScopedEnv() {
    if (env_ != nullptr) {
      env_->PopLocalFrame(nullptr);
      Detach();
    }
  }

  [[nodiscard]] JNIEnv* get() const { return env_; }

 private:
  static constexpr jint kLocalReferences = 16;

  void Detach() {
    if (attached_) {
      vm_->DetachCurrentThread();
    }
  }

  JavaVM* const vm_;
  JNIEnv* env_ = nullptr;
  bool attached_ = false;
};

}

#endif
