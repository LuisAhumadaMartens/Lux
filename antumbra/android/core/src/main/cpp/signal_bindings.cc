#include <jni.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>

#include "jni_runtime.h"
#include "umbra/c_api/c_api.h"

namespace antumbra::android {

namespace {

constexpr jsize kMetadataLongCount = 5;
constexpr jsize kMetadataDoubleCount = 2;
constexpr jsize kCaptionLongCount = 3;

lux_handle ToHandle(jlong handle) { return static_cast<lux_handle>(handle); }

jbyteArray PollTimedMetadata(JNIEnv* env, jclass, jlong handle,
                             jlongArray longs, jdoubleArray doubles) {
  if (!CheckArrayLength(env, longs, kMetadataLongCount) ||
      !CheckArrayLength(env, doubles, kMetadataDoubleCount)) {
    return nullptr;
  }
  lux_timed_metadata value{};
  value.struct_size = sizeof(value);
  uint8_t available = 0;
  jbyteArray data = ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_player_poll_timed_metadata(ToHandle(handle), &value,
                                          reinterpret_cast<uint8_t*>(output),
                                          size, &available);
  });
  if (data == nullptr || available == 0) {
    return nullptr;
  }
  const std::array<jlong, kMetadataLongCount> long_values = {
      static_cast<jlong>(value.kind), static_cast<jlong>(value.id),
      static_cast<jlong>(value.scheme_size),
      static_cast<jlong>(value.value_size),
      static_cast<jlong>(value.payload_size)};
  const std::array<jdouble, kMetadataDoubleCount> double_values = {
      value.start_time, value.duration};
  env->SetLongArrayRegion(longs, 0, kMetadataLongCount, long_values.data());
  env->SetDoubleArrayRegion(doubles, 0, kMetadataDoubleCount,
                            double_values.data());
  return data;
}

jbyteArray TakeCaptionFrame(JNIEnv* env, jclass, jlong handle,
                            jlongArray longs) {
  if (!CheckArrayLength(env, longs, kCaptionLongCount)) {
    return nullptr;
  }
  lux_caption_frame frame{};
  frame.struct_size = sizeof(frame);
  if (!Check(env, lux_player_take_caption_frame(ToHandle(handle), &frame)) ||
      frame.changed == 0) {
    return nullptr;
  }
  const std::array<jlong, kCaptionLongCount> values = {
      static_cast<jlong>(frame.version), static_cast<jlong>(frame.showing),
      static_cast<jlong>(frame.cue_count)};
  env->SetLongArrayRegion(longs, 0, kCaptionLongCount, values.data());
  return ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_player_read_caption_frame(ToHandle(handle), output, size);
  });
}

}

bool RegisterSignalBindings(JNIEnv* env) {
  jclass bindings = env->FindClass("cat/lux/core/LuxNative");
  if (bindings == nullptr) {
    return false;
  }
  const JNINativeMethod methods[] = {
      {"pollTimedMetadata", "(J[J[D)[B",
       reinterpret_cast<void*>(&PollTimedMetadata)},
      {"takeCaptionFrame", "(J[J)[B",
       reinterpret_cast<void*>(&TakeCaptionFrame)},
  };
  const jint result = env->RegisterNatives(
      bindings, methods, static_cast<jint>(std::size(methods)));
  env->DeleteLocalRef(bindings);
  return result == JNI_OK;
}

}
