#include "penumbra/android/jni_caption_settings_source.h"

#include <jni.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/caption_settings.h"
#include "penumbra/android/jni_scoped_env.h"

namespace penumbra::android {
namespace {

constexpr jsize kMaximumReportSize = 16;

absl::Status CheckCall(JNIEnv* env, std::string_view call) {
  if (env->ExceptionCheck() == JNI_FALSE) {
    return absl::OkStatus();
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return absl::UnavailableError(std::string("caption probe failed: ") +
                                std::string(call));
}

void OnCaptionsChanged(JNIEnv*, jobject, jlong handle) {
  reinterpret_cast<JniCaptionSettingsSource*>(static_cast<uintptr_t>(handle))
      ->Dispatch();
}

}

absl::StatusOr<std::shared_ptr<JniCaptionSettingsSource>>
JniCaptionSettingsSource::Create(JNIEnv* env, jobject probe) {
  if (env == nullptr || probe == nullptr) {
    return absl::InvalidArgumentError("a Java probe is required");
  }
  JavaVM* vm = nullptr;
  if (env->GetJavaVM(&vm) != JNI_OK) {
    return absl::UnavailableError("no Java VM");
  }
  jclass type = env->GetObjectClass(probe);
  Methods methods;
  const std::array<std::pair<jmethodID*, std::pair<const char*, const char*>>,
                   3>
      wanted = {{
          {&methods.describe_captions, {"describeCaptions", "()[I"}},
          {&methods.start_observing, {"startObserving", "(J)V"}},
          {&methods.stop_observing, {"stopObserving", "()V"}},
      }};
  for (const auto& [target, signature] : wanted) {
    *target = env->GetMethodID(type, signature.first, signature.second);
    if (absl::Status status = CheckCall(env, signature.first); !status.ok()) {
      env->DeleteLocalRef(type);
      return status;
    }
  }
  const JNINativeMethod native = {const_cast<char*>("nativeOnCaptionsChanged"),
                                  const_cast<char*>("(J)V"),
                                  reinterpret_cast<void*>(&OnCaptionsChanged)};
  const jint registered = env->RegisterNatives(type, &native, 1);
  env->DeleteLocalRef(type);
  if (absl::Status status = CheckCall(env, "RegisterNatives"); !status.ok()) {
    return status;
  }
  if (registered != JNI_OK) {
    return absl::UnavailableError("cannot register the change callback");
  }
  jobject global = env->NewGlobalRef(probe);
  if (global == nullptr) {
    return absl::ResourceExhaustedError("cannot hold the Java probe");
  }
  return std::shared_ptr<JniCaptionSettingsSource>(
      new JniCaptionSettingsSource(vm, global, methods));
}

JniCaptionSettingsSource::JniCaptionSettingsSource(JavaVM* vm, jobject probe,
                                                   const Methods& methods)
    : vm_(vm), probe_(probe), methods_(methods) {}

JniCaptionSettingsSource::~JniCaptionSettingsSource() {
  SetChangeListener(nullptr);
  const ScopedEnv scoped(vm_);
  if (scoped.get() != nullptr) {
    scoped.get()->DeleteGlobalRef(probe_);
  }
}

absl::StatusOr<CaptionSettings> JniCaptionSettingsSource::Read() const {
  const ScopedEnv scoped(vm_);
  JNIEnv* env = scoped.get();
  if (env == nullptr) {
    return absl::UnavailableError("cannot attach the thread to the Java VM");
  }
  auto* array = static_cast<jintArray>(
      env->CallObjectMethod(probe_, methods_.describe_captions));
  if (absl::Status status = CheckCall(env, "describeCaptions"); !status.ok()) {
    return status;
  }
  if (array == nullptr) {
    return absl::UnavailableError("no caption report");
  }
  const jsize size = env->GetArrayLength(array);
  if (size > kMaximumReportSize) {
    return absl::InvalidArgumentError("malformed caption report");
  }
  std::array<jint, kMaximumReportSize> values = {};
  env->GetIntArrayRegion(array, 0, size, values.data());
  return ParseCaptionReport(std::span(values).first(static_cast<size_t>(size)));
}

void JniCaptionSettingsSource::SetChangeListener(
    std::function<void()> listener) {
  const ScopedEnv scoped(vm_);
  JNIEnv* env = scoped.get();
  if (env == nullptr) {
    return;
  }
  const bool observe = static_cast<bool>(listener);
  if (!observe) {
    env->CallVoidMethod(probe_, methods_.stop_observing);
    static_cast<void>(CheckCall(env, "stopObserving"));
  }
  {
    const std::scoped_lock lock(listener_mutex_);
    listener_ = std::move(listener);
  }
  if (observe) {
    env->CallVoidMethod(probe_, methods_.start_observing,
                        static_cast<jlong>(reinterpret_cast<uintptr_t>(this)));
    static_cast<void>(CheckCall(env, "startObserving"));
  }
}

void JniCaptionSettingsSource::Dispatch() {
  std::function<void()> listener;
  {
    const std::scoped_lock lock(listener_mutex_);
    listener = listener_;
  }
  if (listener) {
    listener();
  }
}

}
