#include <jni.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>

#include "jni_runtime.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

namespace antumbra::android {

namespace {

constexpr jsize kPreviousBreakDoubleCount = 4;

struct Mapping {
  jobject adapter = nullptr;
  jmethodID has_mapping = nullptr;
  jmethodID content_time = nullptr;
  jmethodID stream_time = nullptr;
  jmethodID previous_break = nullptr;
};

uint8_t HasMapping(void* user_data) {
  const auto* mapping = static_cast<const Mapping*>(user_data);
  JNIEnv* env = CurrentEnv();
  if (env == nullptr) {
    return 0;
  }
  const jboolean result =
      env->CallBooleanMethod(mapping->adapter, mapping->has_mapping);
  if (ClearPendingException(env)) {
    return 0;
  }
  return result == JNI_TRUE ? 1 : 0;
}

double Convert(const Mapping& mapping, jmethodID method, double time) {
  JNIEnv* env = CurrentEnv();
  if (env == nullptr) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  const jdouble result = env->CallDoubleMethod(mapping.adapter, method, time);
  if (ClearPendingException(env)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  return result;
}

double ContentTimeForStreamTime(void* user_data, double stream_time) {
  const auto* mapping = static_cast<const Mapping*>(user_data);
  return Convert(*mapping, mapping->content_time, stream_time);
}

double StreamTimeForContentTime(void* user_data, double content_time) {
  const auto* mapping = static_cast<const Mapping*>(user_data);
  return Convert(*mapping, mapping->stream_time, content_time);
}

uint8_t PreviousBreakForStreamTime(void* user_data, double stream_time,
                                   lux_ad_break* ad_break, char* id,
                                   std::size_t id_capacity) {
  const auto* mapping = static_cast<const Mapping*>(user_data);
  JNIEnv* env = CurrentEnv();
  if (env == nullptr) {
    return 0;
  }
  jdoubleArray times = env->NewDoubleArray(kPreviousBreakDoubleCount);
  if (times == nullptr) {
    ClearPendingException(env);
    return 0;
  }
  auto* name = static_cast<jbyteArray>(env->CallObjectMethod(
      mapping->adapter, mapping->previous_break, stream_time, times));
  uint8_t found = 0;
  if (!ClearPendingException(env) && name != nullptr) {
    const jsize length = env->GetArrayLength(name);
    if (std::cmp_less_equal(length, id_capacity)) {
      std::array<jdouble, kPreviousBreakDoubleCount> values{};
      env->GetDoubleArrayRegion(times, 0, kPreviousBreakDoubleCount,
                                values.data());
      env->GetByteArrayRegion(name, 0, length, reinterpret_cast<jbyte*>(id));
      ad_break->id_size = static_cast<uint32_t>(length);
      ad_break->start = values[0];
      ad_break->end = values[1];
      ad_break->content_start = values[2];
      ad_break->content_resume = values[3];
      found = 1;
    }
  }
  if (name != nullptr) {
    env->DeleteLocalRef(name);
  }
  env->DeleteLocalRef(times);
  return found;
}

void Release(void* user_data) {
  const std::unique_ptr<Mapping> mapping(static_cast<Mapping*>(user_data));
  if (JNIEnv* env = CurrentEnv(); env != nullptr) {
    DeleteTrackedGlobalRef(env, mapping->adapter);
  }
}

bool FindMethods(JNIEnv* env, jobject adapter, Mapping* mapping) {
  jclass type = env->GetObjectClass(adapter);
  mapping->has_mapping = env->GetMethodID(type, "hasMapping", "()Z");
  if (mapping->has_mapping != nullptr) {
    mapping->content_time = env->GetMethodID(type, "contentTime", "(D)D");
  }
  if (mapping->content_time != nullptr) {
    mapping->stream_time = env->GetMethodID(type, "streamTime", "(D)D");
  }
  if (mapping->stream_time != nullptr) {
    mapping->previous_break =
        env->GetMethodID(type, "previousBreak", "(D[D)[B");
  }
  env->DeleteLocalRef(type);
  return mapping->previous_break != nullptr;
}

void SetAdTimeMapping(JNIEnv* env, jclass, jlong handle, jobject adapter) {
  const auto player = static_cast<lux_handle>(handle);
  if (adapter == nullptr) {
    Check(env, lux_player_set_ad_time_mapping(player, nullptr));
    return;
  }
  auto mapping = std::make_unique<Mapping>();
  if (!FindMethods(env, adapter, mapping.get())) {
    return;
  }
  mapping->adapter = NewTrackedGlobalRef(env, adapter);
  if (mapping->adapter == nullptr) {
    return;
  }
  lux_ad_time_mapping table{};
  table.struct_size = sizeof(table);
  table.user_data = mapping.get();
  table.has_mapping = &HasMapping;
  table.content_time_for_stream_time = &ContentTimeForStreamTime;
  table.stream_time_for_content_time = &StreamTimeForContentTime;
  table.previous_break_for_stream_time = &PreviousBreakForStreamTime;
  table.release = &Release;
  const lux_status status = lux_player_set_ad_time_mapping(player, &table);
  if (status != LUX_STATUS_OK) {
    DeleteTrackedGlobalRef(env, mapping->adapter);
    ThrowStatus(env, status);
    return;
  }
  [[maybe_unused]] Mapping* const owned_by_player = mapping.release();
}

}

bool RegisterAdTimeMappingBindings(JNIEnv* env) {
  jclass bindings = env->FindClass("cat/lux/core/LuxNative");
  if (bindings == nullptr) {
    return false;
  }
  const JNINativeMethod methods[] = {
      {"setAdTimeMapping", "(JLcat/lux/core/LuxAdTimeMappingAdapter;)V",
       reinterpret_cast<void*>(&SetAdTimeMapping)},
  };
  const jint result = env->RegisterNatives(
      bindings, methods, static_cast<jint>(std::size(methods)));
  env->DeleteLocalRef(bindings);
  return result == JNI_OK;
}

}
