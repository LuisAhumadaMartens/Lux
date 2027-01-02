#ifndef LUX_TEST_ANDROID_INSTRUMENTED_REFUSAL_H_
#define LUX_TEST_ANDROID_INSTRUMENTED_REFUSAL_H_

#include <jni.h>

#include <string>
#include <string_view>

#include "absl/status/status.h"

namespace penumbra::android {

inline jlong Refuse(JNIEnv* env, std::string_view stage,
                    const absl::Status& status) {
  const std::string message = std::string(stage) + ": " + status.ToString();
  if (env->ExceptionCheck() == JNI_FALSE) {
    env->ThrowNew(env->FindClass("java/lang/IllegalStateException"),
                  message.c_str());
  }
  return 0;
}

}

#endif
