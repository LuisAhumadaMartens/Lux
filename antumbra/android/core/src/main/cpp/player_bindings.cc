#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#include "jni_runtime.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/error_codes.h"

namespace antumbra::android {

namespace {

constexpr jsize kEntryLongCount = 6;
constexpr jsize kEntryDoubleCount = 2;
constexpr jsize kStatisticsLongCount = 12;
constexpr jsize kStatisticsDoubleCount = 7;

std::atomic<int64_t> g_live_players{0};

lux_handle ToHandle(jlong handle) { return static_cast<lux_handle>(handle); }

constexpr jint kRecordLocalReferences = 16;

struct DiagnosticsTarget {
  jobject adapter = nullptr;
  jmethodID log = nullptr;
  jmethodID trace = nullptr;
};

jobjectArray NewLogFields(JNIEnv* env, const lux_log_record& record) {
  jclass bytes = env->FindClass("[B");
  if (bytes == nullptr) {
    return nullptr;
  }
  jobjectArray array = env->NewObjectArray(
      static_cast<jsize>(record.field_count * 2), bytes, nullptr);
  if (array == nullptr) {
    return nullptr;
  }
  for (std::size_t index = 0; index < record.field_count * 2; ++index) {
    const lux_log_field& field = record.fields[index / 2];
    const bool is_name = index % 2 == 0;
    jbyteArray text = NewBytes(env, is_name ? field.name : field.value,
                               is_name ? field.name_size : field.value_size);
    if (text == nullptr) {
      return nullptr;
    }
    env->SetObjectArrayElement(array, static_cast<jsize>(index), text);
    env->DeleteLocalRef(text);
  }
  return array;
}

class Notifier {
 public:
  Notifier(jobject listener, const DiagnosticsTarget& diagnostics)
      : listener_(listener), diagnostics_(diagnostics) {}
  Notifier(const Notifier&) = delete;
  Notifier& operator=(const Notifier&) = delete;

  ~Notifier() {
    if (JNIEnv* env = CurrentEnv(); env != nullptr) {
      DeleteTrackedGlobalRef(env, listener_);
      if (diagnostics_.adapter != nullptr) {
        DeleteTrackedGlobalRef(env, diagnostics_.adapter);
      }
    }
  }

  void Notify() const {
    JNIEnv* env = CurrentEnv();
    if (env == nullptr) {
      return;
    }
    env->CallVoidMethod(listener_, RunnableRunMethod());
    ClearPendingException(env);
  }

  void Log(const lux_log_record& record) const {
    JNIEnv* env = CurrentEnv();
    if (env == nullptr || diagnostics_.adapter == nullptr) {
      return;
    }
    if (env->PushLocalFrame(kRecordLocalReferences) == JNI_OK) {
      jbyteArray message = NewBytes(env, record.message, record.message_size);
      jobjectArray fields =
          message != nullptr ? NewLogFields(env, record) : nullptr;
      if (fields != nullptr) {
        env->CallVoidMethod(diagnostics_.adapter, diagnostics_.log,
                            static_cast<jint>(record.category),
                            static_cast<jint>(record.level), message, fields);
      }
      ClearPendingException(env);
      env->PopLocalFrame(nullptr);
    }
    ClearPendingException(env);
  }

  void Trace(const lux_trace_record& record) const {
    JNIEnv* env = CurrentEnv();
    if (env == nullptr || diagnostics_.adapter == nullptr) {
      return;
    }
    if (env->PushLocalFrame(kRecordLocalReferences) == JNI_OK) {
      jbyteArray name = NewBytes(env, record.name, record.name_size);
      if (name != nullptr) {
        env->CallVoidMethod(diagnostics_.adapter, diagnostics_.trace,
                            static_cast<jint>(record.category),
                            static_cast<jint>(record.phase), name,
                            static_cast<jlong>(record.value));
      }
      ClearPendingException(env);
      env->PopLocalFrame(nullptr);
    }
    ClearPendingException(env);
  }

 private:
  jobject listener_;
  DiagnosticsTarget diagnostics_;
};

class Registry {
 public:
  uint64_t AddNotifier(std::shared_ptr<Notifier> notifier) {
    const std::scoped_lock lock(mutex_);
    const uint64_t id = next_id_++;
    notifiers_.emplace(id, std::move(notifier));
    return id;
  }

  std::shared_ptr<Notifier> FindNotifier(uint64_t id) {
    const std::scoped_lock lock(mutex_);
    const auto found = notifiers_.find(id);
    return found == notifiers_.end() ? nullptr : found->second;
  }

  void Bind(lux_handle handle, uint64_t id) {
    const std::scoped_lock lock(mutex_);
    bindings_[handle] = id;
  }

  void Release(uint64_t id) {
    std::shared_ptr<Notifier> released;
    {
      const std::scoped_lock lock(mutex_);
      const auto found = notifiers_.find(id);
      if (found != notifiers_.end()) {
        released = std::move(found->second);
        notifiers_.erase(found);
      }
    }
  }

  void ReleaseHandle(lux_handle handle) {
    uint64_t id = 0;
    {
      const std::scoped_lock lock(mutex_);
      const auto found = bindings_.find(handle);
      if (found == bindings_.end()) {
        return;
      }
      id = found->second;
      bindings_.erase(found);
    }
    Release(id);
  }

 private:
  std::mutex mutex_;
  std::unordered_map<uint64_t, std::shared_ptr<Notifier>> notifiers_;
  std::unordered_map<lux_handle, uint64_t> bindings_;
  uint64_t next_id_ = 1;
};

Registry& GetRegistry() {
  static Registry* const registry = new Registry();
  return *registry;
}

void NotifyThunk(void* user_data) {
  const auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(user_data));
  if (const auto notifier = GetRegistry().FindNotifier(id);
      notifier != nullptr) {
    notifier->Notify();
  }
}

void LogThunk(void* user_data, const lux_log_record* record) {
  const auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(user_data));
  if (const auto notifier = GetRegistry().FindNotifier(id);
      notifier != nullptr) {
    notifier->Log(*record);
  }
}

void TraceThunk(void* user_data, const lux_trace_record* record) {
  const auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(user_data));
  if (const auto notifier = GetRegistry().FindNotifier(id);
      notifier != nullptr) {
    notifier->Trace(*record);
  }
}

bool NewDiagnosticsTarget(JNIEnv* env, jobject adapter,
                          DiagnosticsTarget* target) {
  jclass adapter_class = env->GetObjectClass(adapter);
  if (adapter_class == nullptr) {
    return false;
  }
  target->log = env->GetMethodID(adapter_class, "log", "(II[B[[B)V");
  if (target->log != nullptr) {
    target->trace = env->GetMethodID(adapter_class, "trace", "(II[BJ)V");
  }
  env->DeleteLocalRef(adapter_class);
  if (target->trace == nullptr) {
    return false;
  }
  target->adapter = NewTrackedGlobalRef(env, adapter);
  return target->adapter != nullptr;
}

jlong Create(JNIEnv* env, jclass, jobject listener, jboolean headless,
             jobject transport, jobject diagnostics) {
  if (listener == nullptr) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return 0;
  }
  jobject reference = NewTrackedGlobalRef(env, listener);
  if (reference == nullptr) {
    return 0;
  }
  DiagnosticsTarget target;
  if (diagnostics != nullptr &&
      !NewDiagnosticsTarget(env, diagnostics, &target)) {
    DeleteTrackedGlobalRef(env, reference);
    return 0;
  }
  Registry& registry = GetRegistry();
  const uint64_t id =
      registry.AddNotifier(std::make_shared<Notifier>(reference, target));
  lux_player_config config{};
  config.struct_size = sizeof(config);
  config.notify = &NotifyThunk;
  config.user_data = reinterpret_cast<void*>(static_cast<uintptr_t>(id));
  config.headless = headless == JNI_TRUE ? 1U : 0U;
  if (target.adapter != nullptr) {
    config.log = &LogThunk;
    config.trace = &TraceThunk;
  }
  lux_http_transport table{};
  if (transport != nullptr) {
    if (!NewHostTransport(env, transport, &table)) {
      registry.Release(id);
      return 0;
    }
    config.http_transport = &table;
  }
  lux_handle handle = 0;
  const lux_status status = lux_player_create(&config, &handle);
  if (status != LUX_STATUS_OK) {
    if (transport != nullptr) {
      DiscardHostTransport(table);
    }
    registry.Release(id);
    ThrowStatus(env, status);
    return 0;
  }
  registry.Bind(handle, id);
  g_live_players.fetch_add(1, std::memory_order_relaxed);
  return static_cast<jlong>(handle);
}

void Destroy(JNIEnv* env, jclass, jlong handle) {
  if (!Check(env, lux_player_destroy(ToHandle(handle)))) {
    return;
  }
  g_live_players.fetch_sub(1, std::memory_order_relaxed);
  GetRegistry().ReleaseHandle(ToHandle(handle));
}

jint ApiVersion(JNIEnv*, jclass) {
  return static_cast<jint>(lux_c_api_version());
}

jint NegotiateVersion(JNIEnv* env, jclass, jint requested) {
  lux_version_info info{};
  info.struct_size = sizeof(info);
  info.requested_version = static_cast<uint32_t>(requested);
  const lux_status status = lux_negotiate_version(&info);
  if (status != LUX_STATUS_OK && status != LUX_STATUS_UNSUPPORTED) {
    ThrowStatus(env, status);
    return 0;
  }
  return static_cast<jint>(info.supported_version);
}

jlongArray Diagnostics(JNIEnv* env, jclass) {
  const std::array<jlong, 2> values = {
      static_cast<jlong>(g_live_players.load(std::memory_order_relaxed)),
      static_cast<jlong>(LiveGlobalReferences())};
  jlongArray result = env->NewLongArray(static_cast<jsize>(values.size()));
  if (result != nullptr) {
    env->SetLongArrayRegion(result, 0, static_cast<jsize>(values.size()),
                            values.data());
  }
  return result;
}

jintArray NewIntArray(JNIEnv* env, const jint* values, std::size_t count) {
  jintArray result = env->NewIntArray(static_cast<jsize>(count));
  if (result != nullptr) {
    env->SetIntArrayRegion(result, 0, static_cast<jsize>(count), values);
  }
  return result;
}

jintArray StatusCodes(JNIEnv* env, jclass) {
  const jint values[] = {LUX_STATUS_OK,
                         LUX_STATUS_INVALID_ARGUMENT,
                         LUX_STATUS_INVALID_HANDLE,
                         LUX_STATUS_UNSUPPORTED,
                         LUX_STATUS_BUFFER_TOO_SMALL,
                         LUX_STATUS_WRONG_THREAD};
  return NewIntArray(env, values, std::size(values));
}

jintArray ErrorCodes(JNIEnv* env, jclass) {
  const jint values[] = {LUX_ERROR_NETWORK_TIMEOUT,
                         LUX_ERROR_NETWORK_ACCESS_DENIED,
                         LUX_ERROR_NETWORK_REQUEST_FAILED,
                         LUX_ERROR_NETWORK_SCHEME_UNSUPPORTED,
                         LUX_ERROR_NETWORK_URL_INVALID,
                         LUX_ERROR_SOURCE_NOT_FOUND,
                         LUX_ERROR_SOURCE_ACCESS_DENIED,
                         LUX_ERROR_SOURCE_NOT_READABLE,
                         LUX_ERROR_SOURCE_READ_FAILED,
                         LUX_ERROR_NETWORK_SERVER_ERROR,
                         LUX_ERROR_NETWORK_TLS_FAILED,
                         LUX_ERROR_NETWORK_REDIRECT_REFUSED,
                         LUX_ERROR_NETWORK_RANGE_UNSATISFIABLE,
                         LUX_ERROR_NETWORK_TLS_POST_QUANTUM_REQUIRED,
                         LUX_ERROR_MANIFEST_INVALID,
                         LUX_ERROR_MEDIA_CORRUPT,
                         LUX_ERROR_SOURCE_TYPE_UNSUPPORTED,
                         LUX_ERROR_CODEC_UNSUPPORTED,
                         LUX_ERROR_DECODER_FALLBACK,
                         LUX_ERROR_DECODER_INITIALIZATION_FAILED,
                         LUX_ERROR_CAPABILITY_CHANGED,
                         LUX_ERROR_DRM_LICENSE_DENIED,
                         LUX_ERROR_DRM_CONFIGURATION_UNSUPPORTED,
                         LUX_ERROR_DRM_SESSION_INVALID_STATE,
                         LUX_ERROR_DRM_BACKEND_FAILURE,
                         LUX_ERROR_DRM_BACKEND_OPERATION_FAILED,
                         LUX_ERROR_DRM_LICENSE_REQUEST_FAILED,
                         LUX_ERROR_DRM_LICENSE_TIMEOUT,
                         LUX_ERROR_DRM_LICENSE_RESPONSE_INVALID,
                         LUX_ERROR_DRM_KEY_EXPIRED,
                         LUX_ERROR_TEXT_INVALID,
                         LUX_ERROR_TEXT_FEATURE_UNSUPPORTED,
                         LUX_ERROR_ADS_UNAVAILABLE,
                         LUX_ERROR_AD_MODEL_UNAVAILABLE,
                         LUX_ERROR_SETTINGS_INVALID,
                         LUX_ERROR_PLAYER_CANCELLED,
                         LUX_ERROR_PLAYER_INTERNAL,
                         LUX_ERROR_LIVE_BEHIND_WINDOW,
                         LUX_ERROR_PLAYBACK_PATH_UNAVAILABLE,
                         LUX_ERROR_URL_PLAYER_API_GAP};
  return NewIntArray(env, values, std::size(values));
}

template <lux_status (*Call)(lux_handle)>
void Action(JNIEnv* env, jclass, jlong handle) {
  Check(env, Call(ToHandle(handle)));
}

template <lux_status (*Call)(lux_handle, uint8_t*)>
jboolean GetBool(JNIEnv* env, jclass, jlong handle) {
  uint8_t value = 0;
  if (!Check(env, Call(ToHandle(handle), &value))) {
    return JNI_FALSE;
  }
  return value != 0 ? JNI_TRUE : JNI_FALSE;
}

template <lux_status (*Call)(lux_handle, uint8_t)>
void SetBool(JNIEnv* env, jclass, jlong handle, jboolean value) {
  Check(env, Call(ToHandle(handle), value == JNI_TRUE ? 1 : 0));
}

template <lux_status (*Call)(lux_handle, double*)>
jdouble GetDouble(JNIEnv* env, jclass, jlong handle) {
  double value = 0;
  if (!Check(env, Call(ToHandle(handle), &value))) {
    return 0;
  }
  return value;
}

template <lux_status (*Call)(lux_handle, double)>
void SetDouble(JNIEnv* env, jclass, jlong handle, jdouble value) {
  Check(env, Call(ToHandle(handle), value));
}

template <lux_status (*Call)(lux_handle, uint32_t*)>
jint GetUnsigned(JNIEnv* env, jclass, jlong handle) {
  uint32_t value = 0;
  if (!Check(env, Call(ToHandle(handle), &value))) {
    return 0;
  }
  return static_cast<jint>(value);
}

template <lux_status (*Call)(lux_handle, uint32_t)>
void SetUnsigned(JNIEnv* env, jclass, jlong handle, jint value) {
  Check(env, Call(ToHandle(handle), static_cast<uint32_t>(value)));
}

template <lux_status (*Call)(lux_handle, double*, uint8_t*)>
jdouble GetOptionalDouble(JNIEnv* env, jclass, jlong handle) {
  double value = 0;
  uint8_t available = 0;
  if (!Check(env, Call(ToHandle(handle), &value, &available))) {
    return 0;
  }
  return available != 0 ? value : std::numeric_limits<double>::quiet_NaN();
}

template <lux_status (*Call)(lux_handle, double, uint8_t*)>
jboolean SeekFlag(JNIEnv* env, jclass, jlong handle, jdouble value) {
  uint8_t flag = 0;
  if (!Check(env, Call(ToHandle(handle), value, &flag))) {
    return JNI_FALSE;
  }
  return flag != 0 ? JNI_TRUE : JNI_FALSE;
}

template <lux_status (*Call)(lux_handle, char*, std::size_t*)>
jbyteArray GetString(JNIEnv* env, jclass, jlong handle) {
  return ReadSized(env, [handle](char* output, std::size_t* size) {
    return Call(ToHandle(handle), output, size);
  });
}

template <lux_status (*Call)(lux_handle, const char*, std::size_t)>
void SetString(JNIEnv* env, jclass, jlong handle, jbyteArray value) {
  std::string text;
  if (!CopyBytes(env, value, &text)) {
    return;
  }
  Check(env, Call(ToHandle(handle), text.data(), text.size()));
}

template <lux_status (*Call)(lux_handle, const char*, std::size_t, const char*,
                             std::size_t)>
void SetKeyValue(JNIEnv* env, jclass, jlong handle, jbyteArray key,
                 jbyteArray value) {
  std::string key_text;
  std::string value_text;
  if (!CopyBytes(env, key, &key_text) || !CopyBytes(env, value, &value_text)) {
    return;
  }
  Check(env, Call(ToHandle(handle), key_text.data(), key_text.size(),
                  value_text.data(), value_text.size()));
}

jbyteArray SettingsGet(JNIEnv* env, jclass, jlong handle, jbyteArray key) {
  std::string key_text;
  if (!CopyBytes(env, key, &key_text)) {
    return nullptr;
  }
  return ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_settings_get(ToHandle(handle), key_text.data(), key_text.size(),
                            output, size);
  });
}

jint CanPlayType(JNIEnv* env, jclass, jlong handle, jbyteArray type) {
  std::string text;
  if (!CopyBytes(env, type, &text)) {
    return 0;
  }
  uint32_t result = 0;
  if (!Check(env, lux_player_can_play_type(ToHandle(handle), text.data(),
                                           text.size(), &result))) {
    return 0;
  }
  return static_cast<jint>(result);
}

void PlayWithId(JNIEnv* env, jclass, jlong handle, jlong request_id) {
  Check(env, lux_player_play_with_id(ToHandle(handle),
                                     static_cast<uint64_t>(request_id)));
}

void FastSeek(JNIEnv* env, jclass, jlong handle, jdouble seconds) {
  Check(env, lux_player_fast_seek(ToHandle(handle), seconds));
}

jint TimeRangeCount(JNIEnv* env, jclass, jlong handle, jint kind) {
  std::size_t count = 0;
  if (!Check(env, lux_player_get_time_ranges(
                      ToHandle(handle), static_cast<uint32_t>(kind), &count))) {
    return 0;
  }
  return static_cast<jint>(count);
}

jdoubleArray TimeRange(JNIEnv* env, jclass, jlong handle, jint kind,
                       jint index) {
  if (index < 0) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return nullptr;
  }
  double start = 0;
  double end = 0;
  if (!Check(env, lux_player_get_time_range(
                      ToHandle(handle), static_cast<uint32_t>(kind),
                      static_cast<std::size_t>(index), &start, &end))) {
    return nullptr;
  }
  const std::array<jdouble, 2> values = {start, end};
  jdoubleArray result = env->NewDoubleArray(2);
  if (result != nullptr) {
    env->SetDoubleArrayRegion(result, 0, 2, values.data());
  }
  return result;
}

jlongArray NewDatePair(JNIEnv* env, uint8_t available, int64_t value) {
  const std::array<jlong, 2> values = {available != 0 ? 1 : 0,
                                       static_cast<jlong>(value)};
  jlongArray result = env->NewLongArray(2);
  if (result != nullptr) {
    env->SetLongArrayRegion(result, 0, 2, values.data());
  }
  return result;
}

jlongArray GetStartDate(JNIEnv* env, jclass, jlong handle) {
  int64_t value = 0;
  uint8_t available = 0;
  if (!Check(env,
             lux_player_get_start_date(ToHandle(handle), &value, &available))) {
    return nullptr;
  }
  return NewDatePair(env, available, value);
}

jlongArray DateAt(JNIEnv* env, jclass, jlong handle, jdouble seconds) {
  int64_t value = 0;
  uint8_t available = 0;
  if (!Check(env, lux_player_date_at(ToHandle(handle), seconds, &value,
                                     &available))) {
    return nullptr;
  }
  return NewDatePair(env, available, value);
}

void GetStatistics(JNIEnv* env, jclass, jlong handle, jlongArray longs,
                   jdoubleArray doubles) {
  if (!CheckArrayLength(env, longs, kStatisticsLongCount) ||
      !CheckArrayLength(env, doubles, kStatisticsDoubleCount)) {
    return;
  }
  lux_statistics statistics{};
  statistics.struct_size = sizeof(statistics);
  if (!Check(env, lux_player_get_statistics(ToHandle(handle), &statistics))) {
    return;
  }
  const std::array<jlong, kStatisticsLongCount> long_values = {
      static_cast<jlong>(statistics.present_mask),
      static_cast<jlong>(statistics.startup_failures),
      static_cast<jlong>(statistics.rendition_switch_count),
      static_cast<jlong>(statistics.dropped_frames),
      static_cast<jlong>(statistics.display_width),
      static_cast<jlong>(statistics.display_height),
      static_cast<jlong>(statistics.overload_height),
      static_cast<jlong>(statistics.rendition_cap_height),
      static_cast<jlong>(statistics.rendition_cap_reason),
      static_cast<jlong>(statistics.playback_path),
      static_cast<jlong>(statistics.playback_path_reason),
      static_cast<jlong>(statistics.audio_underruns)};
  const std::array<jdouble, kStatisticsDoubleCount> double_values = {
      statistics.average_initial_startup_time_s,
      statistics.playback_failure_percentage,
      statistics.average_playback_stalled_count,
      statistics.average_stalled_time_percentage,
      statistics.average_playback_bitrate_kbps,
      statistics.average_segment_bitrate_bps,
      statistics.live_latency_ms};
  env->SetLongArrayRegion(longs, 0, kStatisticsLongCount, long_values.data());
  env->SetDoubleArrayRegion(doubles, 0, kStatisticsDoubleCount,
                            double_values.data());
}

jbyteArray GetError(JNIEnv* env, jclass, jlong handle, jintArray code) {
  if (!CheckArrayLength(env, code, 1)) {
    return nullptr;
  }
  lux_error_info info{};
  info.struct_size = sizeof(info);
  jbyteArray message = ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_player_get_error(ToHandle(handle), &info, output, size);
  });
  if (message == nullptr) {
    return nullptr;
  }
  const jint value = static_cast<jint>(info.code);
  env->SetIntArrayRegion(code, 0, 1, &value);
  return message;
}

jbyteArray PollEntry(JNIEnv* env, jclass, jlong handle, jlongArray longs,
                     jdoubleArray doubles) {
  if (!CheckArrayLength(env, longs, kEntryLongCount) ||
      !CheckArrayLength(env, doubles, kEntryDoubleCount)) {
    return nullptr;
  }
  lux_queue_entry entry{};
  std::string detail;
  uint8_t available = 0;
  lux_status status = LUX_STATUS_BUFFER_TOO_SMALL;
  for (int attempt = 0;
       attempt < kMaxSizedAttempts && status == LUX_STATUS_BUFFER_TOO_SMALL;
       ++attempt) {
    entry = lux_queue_entry{};
    entry.struct_size = sizeof(entry);
    std::size_t size = detail.size();
    available = 0;
    status = lux_player_poll_entry_with_detail(
        ToHandle(handle), &entry, detail.empty() ? nullptr : detail.data(),
        &size, &available);
    if (status == LUX_STATUS_BUFFER_TOO_SMALL) {
      detail.assign(size, '\0');
    } else if (status == LUX_STATUS_OK) {
      detail.resize(available != 0 ? size : 0U);
    }
  }
  if (!Check(env, status) || available == 0) {
    return nullptr;
  }
  const std::array<jlong, kEntryLongCount> long_values = {
      static_cast<jlong>(entry.kind),
      static_cast<jlong>(entry.event.type),
      static_cast<jlong>(entry.event.sequence),
      static_cast<jlong>(entry.event.error_code),
      static_cast<jlong>(entry.request_id),
      static_cast<jlong>(entry.play_result)};
  const std::array<jdouble, kEntryDoubleCount> double_values = {
      entry.event.current_time, entry.event.duration};
  env->SetLongArrayRegion(longs, 0, kEntryLongCount, long_values.data());
  env->SetDoubleArrayRegion(doubles, 0, kEntryDoubleCount,
                            double_values.data());
  return NewBytes(env, detail.data(), detail.size());
}

void SetVideoSurface(JNIEnv* env, jclass type, jlong handle, jobject surface) {
  static_cast<void>(type);
  ANativeWindow* window = nullptr;
  if (surface != nullptr) {
    window = ANativeWindow_fromSurface(env, surface);
    if (window == nullptr) {
      ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
      return;
    }
  }
  const lux_status status =
      lux_player_set_video_output(ToHandle(handle), window);
  if (window != nullptr) {
    ANativeWindow_release(window);
  }
  Check(env, status);
}

}

bool RegisterPlayerBindings(JNIEnv* env) {
  jclass bindings = env->FindClass("cat/lux/core/LuxNative");
  if (bindings == nullptr) {
    return false;
  }
  const JNINativeMethod methods[] = {
      {"apiVersion", "()I", reinterpret_cast<void*>(&ApiVersion)},
      {"negotiateVersion", "(I)I", reinterpret_cast<void*>(&NegotiateVersion)},
      {"diagnostics", "()[J", reinterpret_cast<void*>(&Diagnostics)},
      {"statusCodes", "()[I", reinterpret_cast<void*>(&StatusCodes)},
      {"errorCodes", "()[I", reinterpret_cast<void*>(&ErrorCodes)},
      {"create",
       "(Ljava/lang/Runnable;ZLcat/lux/core/LuxHttpTransportAdapter;"
       "Lcat/lux/core/LuxDiagnosticsAdapter;)J",
       reinterpret_cast<void*>(&Create)},
      {"destroy", "(J)V", reinterpret_cast<void*>(&Destroy)},
      {"setVideoSurface", "(JLandroid/view/Surface;)V",
       reinterpret_cast<void*>(&SetVideoSurface)},
      {"getSource", "(J)[B",
       reinterpret_cast<void*>(&GetString<lux_player_get_source>)},
      {"setSource", "(J[B)V",
       reinterpret_cast<void*>(&SetString<lux_player_set_source>)},
      {"load", "(J)V", reinterpret_cast<void*>(&Action<lux_player_load>)},
      {"play", "(J)V", reinterpret_cast<void*>(&Action<lux_player_play>)},
      {"playWithId", "(JJ)V", reinterpret_cast<void*>(&PlayWithId)},
      {"pause", "(J)V", reinterpret_cast<void*>(&Action<lux_player_pause>)},
      {"fastSeek", "(JD)V", reinterpret_cast<void*>(&FastSeek)},
      {"canPlayType", "(J[B)I", reinterpret_cast<void*>(&CanPlayType)},
      {"getPaused", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_paused>)},
      {"getEnded", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_ended>)},
      {"getSeeking", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_seeking>)},
      {"getAutoplay", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_autoplay>)},
      {"setAutoplay", "(JZ)V",
       reinterpret_cast<void*>(&SetBool<lux_player_set_autoplay>)},
      {"getLoop", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_loop>)},
      {"setLoop", "(JZ)V",
       reinterpret_cast<void*>(&SetBool<lux_player_set_loop>)},
      {"getMuted", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_muted>)},
      {"setMuted", "(JZ)V",
       reinterpret_cast<void*>(&SetBool<lux_player_set_muted>)},
      {"getPreservesPitch", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_get_preserves_pitch>)},
      {"setPreservesPitch", "(JZ)V",
       reinterpret_cast<void*>(&SetBool<lux_player_set_preserves_pitch>)},
      {"getDuration", "(J)D",
       reinterpret_cast<void*>(&GetDouble<lux_player_get_duration>)},
      {"getCurrentTime", "(J)D",
       reinterpret_cast<void*>(&GetDouble<lux_player_get_current_time>)},
      {"setCurrentTime", "(JD)V",
       reinterpret_cast<void*>(&SetDouble<lux_player_set_current_time>)},
      {"getVolume", "(J)D",
       reinterpret_cast<void*>(&GetDouble<lux_player_get_volume>)},
      {"setVolume", "(JD)V",
       reinterpret_cast<void*>(&SetDouble<lux_player_set_volume>)},
      {"getPlaybackRate", "(J)D",
       reinterpret_cast<void*>(&GetDouble<lux_player_get_playback_rate>)},
      {"setPlaybackRate", "(JD)V",
       reinterpret_cast<void*>(&SetDouble<lux_player_set_playback_rate>)},
      {"getDefaultPlaybackRate", "(J)D",
       reinterpret_cast<void*>(
           &GetDouble<lux_player_get_default_playback_rate>)},
      {"setDefaultPlaybackRate", "(JD)V",
       reinterpret_cast<void*>(
           &SetDouble<lux_player_set_default_playback_rate>)},
      {"getContentTime", "(J)D",
       reinterpret_cast<void*>(&GetDouble<lux_player_get_content_time>)},
      {"getPreload", "(J)I",
       reinterpret_cast<void*>(&GetUnsigned<lux_player_get_preload>)},
      {"setPreload", "(JI)V",
       reinterpret_cast<void*>(&SetUnsigned<lux_player_set_preload>)},
      {"getReadyState", "(J)I",
       reinterpret_cast<void*>(&GetUnsigned<lux_player_get_ready_state>)},
      {"getNetworkState", "(J)I",
       reinterpret_cast<void*>(&GetUnsigned<lux_player_get_network_state>)},
      {"timeRangeCount", "(JI)I", reinterpret_cast<void*>(&TimeRangeCount)},
      {"timeRange", "(JII)[D", reinterpret_cast<void*>(&TimeRange)},
      {"getStartDate", "(J)[J", reinterpret_cast<void*>(&GetStartDate)},
      {"dateAt", "(JD)[J", reinterpret_cast<void*>(&DateAt)},
      {"seekToLive", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_seek_to_live>)},
      {"isAtLiveEdge", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_is_at_live_edge>)},
      {"getLiveLatency", "(J)D",
       reinterpret_cast<void*>(
           &GetOptionalDouble<lux_player_get_live_latency>)},
      {"getTargetLatency", "(J)D",
       reinterpret_cast<void*>(
           &GetOptionalDouble<lux_player_get_target_latency>)},
      {"seekToContentTime", "(JD)Z",
       reinterpret_cast<void*>(&SeekFlag<lux_player_seek_to_content_time>)},
      {"getStatistics", "(J[J[D)V", reinterpret_cast<void*>(&GetStatistics)},
      {"getError", "(J[I)[B", reinterpret_cast<void*>(&GetError)},
      {"pollEntry", "(J[J[D)[B", reinterpret_cast<void*>(&PollEntry)},
      {"settingsGet", "(J[B)[B", reinterpret_cast<void*>(&SettingsGet)},
      {"settingsSet", "(J[B[B)V",
       reinterpret_cast<void*>(&SetKeyValue<lux_settings_set>)},
      {"settingsSetApp", "(J[B[B)V",
       reinterpret_cast<void*>(&SetKeyValue<lux_settings_set_app>)},
      {"settingsResetUser", "(J[B)V",
       reinterpret_cast<void*>(&SetString<lux_settings_reset_user>)},
      {"clearVideoTrackSelection", "(J)Z",
       reinterpret_cast<void*>(
           &GetBool<lux_player_clear_video_track_selection>)},
      {"endClientSideAdBreak", "(J)V",
       reinterpret_cast<void*>(&Action<lux_player_end_client_side_ad_break>)},
      {"getCurrentAdBreakTime", "(J)D",
       reinterpret_cast<void*>(
           &GetDouble<lux_player_get_current_ad_break_time>)},
      {"canSkipAdBreak", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_can_skip_ad_break>)},
      {"skipAdBreak", "(J)Z",
       reinterpret_cast<void*>(&GetBool<lux_player_skip_ad_break>)},
      {"setAdRestrictionsEnabled", "(JZ)V",
       reinterpret_cast<void*>(
           &SetBool<lux_player_set_ad_restrictions_enabled>)},
      {"setTimedMetadataEnabled", "(JZ)V",
       reinterpret_cast<void*>(
           &SetBool<lux_player_set_timed_metadata_enabled>)},
  };
  const jint result = env->RegisterNatives(
      bindings, methods, static_cast<jint>(std::size(methods)));
  env->DeleteLocalRef(bindings);
  return result == JNI_OK;
}

}
