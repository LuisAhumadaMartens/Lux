#include <jni.h>

#include <array>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "penumbra/android/caption_preference_provider.h"
#include "penumbra/android/jni_caption_settings_source.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace {

std::string Describe(const penumbra::CaptionPreferences& preferences) {
  std::ostringstream text;
  const auto color = [&text](const char* name,
                             const std::optional<penumbra::CaptionColor>& value,
                             const std::optional<double>& opacity) {
    if (value.has_value() && opacity.has_value()) {
      text << name << '=' << static_cast<int>(value->red) << ','
           << static_cast<int>(value->green) << ','
           << static_cast<int>(value->blue) << ',' << *opacity << ';';
    }
  };
  if (preferences.enabled.has_value()) {
    text << "enabled=" << *preferences.enabled << ';';
  }
  if (preferences.font_size_scale.has_value()) {
    text << "scale=" << *preferences.font_size_scale << ';';
  }
  if (preferences.font_family.has_value()) {
    text << "family=" << static_cast<int>(*preferences.font_family) << ';';
  }
  color("text", preferences.text_color, preferences.text_opacity);
  color("background", preferences.background_color,
        preferences.background_opacity);
  color("window", preferences.window_color, preferences.window_opacity);
  if (preferences.edge_style.has_value()) {
    text << "edge=" << static_cast<int>(*preferences.edge_style) << ';';
  }
  return text.str();
}

class Recorder final : public penumbra::CaptionPreferencesObserver {
 public:
  void OnCaptionPreferencesChanged(
      const penumbra::CaptionPreferences& preferences) override {
    const std::scoped_lock lock(mutex_);
    latest_ = Describe(preferences);
  }

  std::string Latest() const {
    const std::scoped_lock lock(mutex_);
    return latest_;
  }

 private:
  mutable std::mutex mutex_;
  std::string latest_ = "none";
};

struct Session {
  std::shared_ptr<Recorder> recorder;
  std::unique_ptr<penumbra::android::AndroidCaptionPreferenceProvider> provider;
};

Session* FromHandle(jlong handle) { return reinterpret_cast<Session*>(handle); }

jlong Create(JNIEnv* env, jobject, jobject probe) {
  auto source = penumbra::android::JniCaptionSettingsSource::Create(env, probe);
  if (!source.ok()) {
    return 0;
  }
  auto session = std::make_unique<Session>();
  session->recorder = std::make_shared<Recorder>();
  session->provider =
      std::make_unique<penumbra::android::AndroidCaptionPreferenceProvider>(
          *std::move(source));
  if (!session->provider->SetCaptionPreferencesObserver(session->recorder)
           .ok()) {
    return 0;
  }
  return reinterpret_cast<jlong>(session.release());
}

jstring Read(JNIEnv* env, jobject, jlong handle) {
  const auto preferences =
      FromHandle(handle)->provider->GetCaptionPreferences();
  return env->NewStringUTF(preferences.ok() ? Describe(*preferences).c_str()
                                            : "error");
}

jstring Observed(JNIEnv* env, jobject, jlong handle) {
  return env->NewStringUTF(FromHandle(handle)->recorder->Latest().c_str());
}

void Destroy(JNIEnv*, jobject, jlong handle) { delete FromHandle(handle); }

}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
    return JNI_ERR;
  }
  jclass type = env->FindClass("cat/lux/port/CaptionNative");
  if (type == nullptr) {
    return JNI_ERR;
  }
  const std::array<JNINativeMethod, 4> methods = {{
      {const_cast<char*>("create"),
       const_cast<char*>("(Lcat/lux/port/LuxCaptionProbe;)J"),
       reinterpret_cast<void*>(&Create)},
      {const_cast<char*>("read"), const_cast<char*>("(J)Ljava/lang/String;"),
       reinterpret_cast<void*>(&Read)},
      {const_cast<char*>("observed"),
       const_cast<char*>("(J)Ljava/lang/String;"),
       reinterpret_cast<void*>(&Observed)},
      {const_cast<char*>("destroy"), const_cast<char*>("(J)V"),
       reinterpret_cast<void*>(&Destroy)},
  }};
  if (env->RegisterNatives(type, methods.data(),
                           static_cast<jint>(methods.size())) != JNI_OK) {
    return JNI_ERR;
  }
  return JNI_VERSION_1_6;
}
