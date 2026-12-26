#include <jni.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "penumbra/android/capability_provider.h"
#include "penumbra/android/jni_platform_probe.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"

namespace {

constexpr jint kSupported = 1;
constexpr jint kSmooth = 2;
constexpr jint kPowerEfficient = 4;
constexpr jint kFailed = -1;

struct Session {
  std::atomic<jint> changes = 0;
  std::unique_ptr<penumbra::android::AndroidCapabilityProvider> provider;
};

std::string ToString(JNIEnv* env, jbyteArray bytes) {
  std::string text(static_cast<size_t>(env->GetArrayLength(bytes)), '\0');
  env->GetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()),
                          reinterpret_cast<jbyte*>(text.data()));
  return text;
}

Session* FromHandle(jlong handle) { return reinterpret_cast<Session*>(handle); }

jlong Create(JNIEnv* env, jobject, jobject probe, jboolean allow_software) {
  auto platform = penumbra::android::JniPlatformProbe::Create(env, probe);
  if (!platform.ok()) {
    return 0;
  }
  auto session = std::make_unique<Session>();
  session->provider =
      std::make_unique<penumbra::android::AndroidCapabilityProvider>(
          *std::move(platform),
          penumbra::android::DecodePolicy{
              .allow_software_decoders = allow_software == JNI_TRUE,
              .blocklist = penumbra::kDecoderBlocklist,
              .ignored_blocklist_entries = {}});
  session->provider->SetChangeObserver(
      [counter = &session->changes] { counter->fetch_add(1); });
  return reinterpret_cast<jlong>(session.release());
}

jint Query(JNIEnv* env, jobject, jlong handle, jbyteArray codec_string,
           jint width, jint height, jint frame_rate, jint channels) {
  penumbra::CapabilityRequest request;
  request.stream.codec_string = ToString(env, codec_string);
  if (width > 0) {
    penumbra::VideoInfo video;
    video.coded_width = width;
    video.coded_height = height;
    video.frame_rate = penumbra::Rational::Create(frame_rate, 1)
                           .value_or(penumbra::Rational());
    request.stream.format = video;
  } else {
    penumbra::AudioInfo audio;
    audio.channel_count = channels;
    request.stream.format = audio;
  }
  const auto capability = FromHandle(handle)->provider->QueryDecoding(request);
  if (!capability.ok()) {
    return kFailed;
  }
  return (capability->supported ? kSupported : 0) |
         (capability->smooth ? kSmooth : 0) |
         (capability->power_efficient ? kPowerEfficient : 0);
}

jint Changes(JNIEnv*, jobject, jlong handle) {
  return FromHandle(handle)->changes.load();
}

jint DisplayModes(JNIEnv*, jobject, jlong handle) {
  const auto output = FromHandle(handle)->provider->QueryOutput();
  return output.ok() ? static_cast<jint>(output->display.modes.size())
                     : kFailed;
}

void Destroy(JNIEnv*, jobject, jlong handle) { delete FromHandle(handle); }

}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
    return JNI_ERR;
  }
  jclass type = env->FindClass("cat/lux/port/CapabilityNative");
  if (type == nullptr) {
    return JNI_ERR;
  }
  const std::array<JNINativeMethod, 5> methods = {{
      {const_cast<char*>("create"),
       const_cast<char*>("(Lcat/lux/port/LuxCapabilityProbe;Z)J"),
       reinterpret_cast<void*>(&Create)},
      {const_cast<char*>("query"), const_cast<char*>("(J[BIIII)I"),
       reinterpret_cast<void*>(&Query)},
      {const_cast<char*>("changes"), const_cast<char*>("(J)I"),
       reinterpret_cast<void*>(&Changes)},
      {const_cast<char*>("displayModes"), const_cast<char*>("(J)I"),
       reinterpret_cast<void*>(&DisplayModes)},
      {const_cast<char*>("destroy"), const_cast<char*>("(J)V"),
       reinterpret_cast<void*>(&Destroy)},
  }};
  if (env->RegisterNatives(type, methods.data(),
                           static_cast<jint>(methods.size())) != JNI_OK) {
    return JNI_ERR;
  }
  return JNI_VERSION_1_6;
}
