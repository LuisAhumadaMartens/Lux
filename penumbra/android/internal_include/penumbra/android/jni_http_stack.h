#ifndef PENUMBRA_ANDROID_JNI_HTTP_STACK_H_
#define PENUMBRA_ANDROID_JNI_HTTP_STACK_H_

#include <jni.h>

#include <memory>

#include "absl/status/statusor.h"
#include "penumbra/android/http_stack.h"

namespace penumbra::android {

enum class HttpStackKind { kAuto = 0, kHttpEngine = 1, kUrlConnection = 2 };

absl::StatusOr<std::shared_ptr<HttpStack>> CreateJniHttpStack(
    JNIEnv* env, jobject context, HttpStackKind kind);

}

#endif
