#include <jni.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

#include "jni_runtime.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

namespace antumbra::android {

namespace {

constexpr jsize kAudioTrackIntCount = 5;
constexpr jsize kVideoTrackLongCount = 13;
constexpr jsize kTextTrackIntCount = 2;
constexpr jsize kActiveCueLongCount = 1;
constexpr jsize kActiveCueDoubleCount = 2;
constexpr jsize kCueSizeCount = 2;
constexpr jsize kCueLongCount = 8;
constexpr jsize kCueDoubleCount = 9;
constexpr jsize kRunLongCount = 13;
constexpr jsize kRunDoubleCount = 2;
constexpr jsize kBitmapLongCount = 4;
constexpr jsize kBitmapDoubleCount = 6;

constexpr int kTextTrackId = 0;
constexpr int kTextTrackLabel = 1;
constexpr int kTextTrackLanguage = 2;

lux_handle ToHandle(jlong handle) { return static_cast<lux_handle>(handle); }

bool CheckIndex(JNIEnv* env, jint index) {
  if (index < 0) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return false;
  }
  return true;
}

class ScopedTextTrack {
 public:
  ScopedTextTrack(JNIEnv* env, jlong player, jint index) {
    if (CheckIndex(env, index)) {
      valid_ = Check(
          env, lux_player_text_track_at(
                   ToHandle(player), static_cast<std::size_t>(index), &track_));
    }
  }
  ScopedTextTrack(const ScopedTextTrack&) = delete;
  ScopedTextTrack& operator=(const ScopedTextTrack&) = delete;

  ~ScopedTextTrack() {
    if (valid_) {
      lux_text_track_release(track_);
    }
  }

  [[nodiscard]] bool Valid() const { return valid_; }
  [[nodiscard]] lux_track_handle get() const { return track_; }

 private:
  lux_track_handle track_ = 0;
  bool valid_ = false;
};

jlongArray NewLongPair(JNIEnv* env, jlong first, jlong second) {
  const std::array<jlong, 2> values = {first, second};
  jlongArray result = env->NewLongArray(2);
  if (result != nullptr) {
    env->SetLongArrayRegion(result, 0, 2, values.data());
  }
  return result;
}

template <lux_status (*Call)(lux_handle, std::size_t*)>
jint Count(JNIEnv* env, jclass, jlong handle) {
  std::size_t count = 0;
  if (!Check(env, Call(ToHandle(handle), &count))) {
    return 0;
  }
  return static_cast<jint>(count);
}

template <lux_status (*Call)(lux_handle, const char*, std::size_t, uint8_t*)>
jboolean Select(JNIEnv* env, jclass, jlong handle, jbyteArray id) {
  std::string text;
  if (!CopyBytes(env, id, &text)) {
    return JNI_FALSE;
  }
  uint8_t selected = 0;
  if (!Check(env,
             Call(ToHandle(handle), text.data(), text.size(), &selected))) {
    return JNI_FALSE;
  }
  return selected != 0 ? JNI_TRUE : JNI_FALSE;
}

jbyteArray AudioTrack(JNIEnv* env, jclass, jlong handle, jint index,
                      jintArray ints) {
  if (!CheckIndex(env, index) ||
      !CheckArrayLength(env, ints, kAudioTrackIntCount)) {
    return nullptr;
  }
  lux_audio_track track{};
  track.struct_size = sizeof(track);
  jbyteArray strings = ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_player_audio_track_at(ToHandle(handle),
                                     static_cast<std::size_t>(index), &track,
                                     output, size);
  });
  if (strings == nullptr) {
    return nullptr;
  }
  const std::array<jint, kAudioTrackIntCount> values = {
      static_cast<jint>(track.kind), static_cast<jint>(track.enabled),
      static_cast<jint>(track.id_size), static_cast<jint>(track.label_size),
      static_cast<jint>(track.language_size)};
  env->SetIntArrayRegion(ints, 0, kAudioTrackIntCount, values.data());
  return strings;
}

jbyteArray VideoTrack(JNIEnv* env, jclass, jlong handle, jint index,
                      jlongArray longs) {
  if (!CheckIndex(env, index) ||
      !CheckArrayLength(env, longs, kVideoTrackLongCount)) {
    return nullptr;
  }
  lux_video_track track{};
  track.struct_size = sizeof(track);
  jbyteArray strings = ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_player_video_track_at(ToHandle(handle),
                                     static_cast<std::size_t>(index), &track,
                                     output, size);
  });
  if (strings == nullptr) {
    return nullptr;
  }
  const std::array<jlong, kVideoTrackLongCount> values = {
      static_cast<jlong>(track.kind),
      static_cast<jlong>(track.selected),
      static_cast<jlong>(track.height),
      static_cast<jlong>(track.bitrate_bps),
      static_cast<jlong>(track.id_size),
      static_cast<jlong>(track.label_size),
      static_cast<jlong>(track.language_size),
      static_cast<jlong>(track.codec_size),
      static_cast<jlong>(track.width),
      static_cast<jlong>(track.codec_family),
      std::bit_cast<jlong>(track.frame_rate),
      static_cast<jlong>(track.dynamic_range),
      static_cast<jlong>(track.playable)};
  env->SetLongArrayRegion(longs, 0, kVideoTrackLongCount, values.data());
  return strings;
}

void TextTrackInfo(JNIEnv* env, jclass, jlong handle, jint index,
                   jintArray ints) {
  if (!CheckArrayLength(env, ints, kTextTrackIntCount)) {
    return;
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return;
  }
  uint32_t kind = 0;
  uint32_t mode = 0;
  if (!Check(env, lux_text_track_get_kind(track.get(), &kind)) ||
      !Check(env, lux_text_track_get_mode(track.get(), &mode))) {
    return;
  }
  const std::array<jint, kTextTrackIntCount> values = {static_cast<jint>(kind),
                                                       static_cast<jint>(mode)};
  env->SetIntArrayRegion(ints, 0, kTextTrackIntCount, values.data());
}

using TrackStringCall = lux_status (*)(lux_track_handle, char*, std::size_t*);

TrackStringCall StringCallFor(jint field) {
  if (field == kTextTrackId) {
    return &lux_text_track_get_id;
  }
  if (field == kTextTrackLabel) {
    return &lux_text_track_get_label;
  }
  return field == kTextTrackLanguage ? &lux_text_track_get_language : nullptr;
}

jbyteArray TextTrackString(JNIEnv* env, jclass, jlong handle, jint index,
                           jint field) {
  const TrackStringCall call = StringCallFor(field);
  if (call == nullptr) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return nullptr;
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return nullptr;
  }
  return ReadSized(env, [&](char* output, std::size_t* size) {
    return call(track.get(), output, size);
  });
}

void SetTextTrackMode(JNIEnv* env, jclass, jlong handle, jint index,
                      jint mode) {
  const ScopedTextTrack track(env, handle, index);
  if (track.Valid()) {
    Check(env,
          lux_text_track_set_mode(track.get(), static_cast<uint32_t>(mode)));
  }
}

jint AddedTextTrackIndex(JNIEnv* env, jlong handle, lux_track_handle track) {
  lux_text_track_release(track);
  std::size_t count = 0;
  if (!Check(env, lux_player_text_track_count(ToHandle(handle), &count))) {
    return 0;
  }
  return static_cast<jint>(count) - 1;
}

jint AddTextTrack(JNIEnv* env, jclass, jlong handle, jint kind,
                  jbyteArray label, jbyteArray language) {
  std::string label_text;
  std::string language_text;
  if (!CopyBytes(env, label, &label_text) ||
      !CopyBytes(env, language, &language_text)) {
    return 0;
  }
  lux_track_handle track = 0;
  if (!Check(env, lux_player_add_text_track(
                      ToHandle(handle), static_cast<uint32_t>(kind),
                      label_text.c_str(), label_text.size(),
                      language_text.c_str(), language_text.size(), &track))) {
    return 0;
  }
  return AddedTextTrackIndex(env, handle, track);
}

jint AddTextTrackFromUrl(JNIEnv* env, jclass, jlong handle, jint kind,
                         jbyteArray url, jbyteArray label,
                         jbyteArray language) {
  std::string url_text;
  std::string label_text;
  std::string language_text;
  if (!CopyBytes(env, url, &url_text) || !CopyBytes(env, label, &label_text) ||
      !CopyBytes(env, language, &language_text)) {
    return 0;
  }
  lux_track_handle track = 0;
  if (!Check(env, lux_player_add_text_track_from_url(
                      ToHandle(handle), static_cast<uint32_t>(kind),
                      url_text.c_str(), url_text.size(), label_text.c_str(),
                      label_text.size(), language_text.c_str(),
                      language_text.size(), &track))) {
    return 0;
  }
  return AddedTextTrackIndex(env, handle, track);
}

void RemoveTextTrack(JNIEnv* env, jclass, jlong handle, jint index) {
  const ScopedTextTrack track(env, handle, index);
  if (track.Valid()) {
    Check(env, lux_player_remove_text_track(ToHandle(handle), track.get()));
  }
}

jint ActiveCueCount(JNIEnv* env, jclass, jlong handle, jint index) {
  const ScopedTextTrack track(env, handle, index);
  std::size_t count = 0;
  if (!track.Valid() ||
      !Check(env, lux_text_track_active_cue_count(track.get(), &count))) {
    return 0;
  }
  return static_cast<jint>(count);
}

jbyteArray ActiveCue(JNIEnv* env, jclass, jlong handle, jint index,
                     jint cue_index, jlongArray longs, jdoubleArray doubles) {
  if (!CheckIndex(env, cue_index) ||
      !CheckArrayLength(env, longs, kActiveCueLongCount) ||
      !CheckArrayLength(env, doubles, kActiveCueDoubleCount)) {
    return nullptr;
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return nullptr;
  }
  lux_text_cue cue{};
  cue.struct_size = sizeof(cue);
  jbyteArray text = ReadSized(env, [&](char* output, std::size_t* size) {
    return lux_text_track_active_cue_at(
        track.get(), static_cast<std::size_t>(cue_index), &cue, output, size);
  });
  if (text == nullptr) {
    return nullptr;
  }
  const auto id = static_cast<jlong>(cue.id);
  const std::array<jdouble, kActiveCueDoubleCount> times = {cue.start_time,
                                                            cue.end_time};
  env->SetLongArrayRegion(longs, 0, kActiveCueLongCount, &id);
  env->SetDoubleArrayRegion(doubles, 0, kActiveCueDoubleCount, times.data());
  return text;
}

jint CueCount(JNIEnv* env, jclass, jlong handle, jint index) {
  const ScopedTextTrack track(env, handle, index);
  std::size_t count = 0;
  if (!track.Valid() ||
      !Check(env, lux_text_track_cue_count(track.get(), &count))) {
    return 0;
  }
  return static_cast<jint>(count);
}

void CueSizes(JNIEnv* env, jclass, jlong handle, jint index, jint cue_index,
              jintArray sizes) {
  if (!CheckIndex(env, cue_index) ||
      !CheckArrayLength(env, sizes, kCueSizeCount)) {
    return;
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return;
  }
  lux_styled_cue cue{};
  cue.struct_size = sizeof(cue);
  std::size_t run_count = 0;
  std::size_t data_size = 0;
  const lux_status status =
      lux_text_track_cue_at(track.get(), static_cast<std::size_t>(cue_index),
                            &cue, nullptr, &run_count, nullptr, &data_size);
  if (status != LUX_STATUS_BUFFER_TOO_SMALL && !Check(env, status)) {
    return;
  }
  const std::array<jint, kCueSizeCount> values = {static_cast<jint>(run_count),
                                                  static_cast<jint>(data_size)};
  env->SetIntArrayRegion(sizes, 0, kCueSizeCount, values.data());
}

jbyteArray ReadCue(JNIEnv* env, jclass, jlong handle, jint index,
                   jint cue_index, jlongArray longs, jdoubleArray doubles,
                   jlongArray run_longs, jdoubleArray run_doubles,
                   jint data_capacity) {
  if (!CheckIndex(env, cue_index) || !CheckIndex(env, data_capacity) ||
      !CheckArrayLength(env, longs, kCueLongCount) ||
      !CheckArrayLength(env, doubles, kCueDoubleCount) ||
      !CheckArrayLength(env, run_longs, 0) ||
      !CheckArrayLength(env, run_doubles, 0)) {
    return nullptr;
  }
  const jsize run_capacity = env->GetArrayLength(run_longs) / kRunLongCount;
  if (!CheckArrayLength(env, run_doubles, run_capacity * kRunDoubleCount)) {
    return nullptr;
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return nullptr;
  }
  std::vector<lux_styled_run> runs(static_cast<std::size_t>(run_capacity));
  std::vector<uint8_t> data(static_cast<std::size_t>(data_capacity));
  lux_styled_cue cue{};
  cue.struct_size = sizeof(cue);
  cue.run_struct_size = sizeof(lux_styled_run);
  std::size_t run_count = runs.size();
  std::size_t data_size = data.size();
  if (!Check(env, lux_text_track_cue_at(
                      track.get(), static_cast<std::size_t>(cue_index), &cue,
                      runs.empty() ? nullptr : runs.data(), &run_count,
                      data.empty() ? nullptr : data.data(), &data_size))) {
    return nullptr;
  }
  const std::array<jlong, kCueLongCount> long_values = {
      static_cast<jlong>(cue.flags),
      static_cast<jlong>(cue.id),
      static_cast<jlong>(cue.ass_placement),
      static_cast<jlong>(cue.region_size),
      static_cast<jlong>(cue.alignment_size),
      static_cast<jlong>(cue.position_alignment_size),
      static_cast<jlong>(cue.line_alignment_size),
      static_cast<jlong>(cue.ruby_annotation_size)};
  const std::array<jdouble, kCueDoubleCount> double_values = {
      cue.start_time,
      cue.end_time,
      cue.line,
      cue.position,
      cue.size,
      cue.fade_in_seconds,
      cue.fade_out_seconds,
      cue.ass_script_height,
      cue.shear_percent};
  env->SetLongArrayRegion(longs, 0, kCueLongCount, long_values.data());
  env->SetDoubleArrayRegion(doubles, 0, kCueDoubleCount, double_values.data());
  for (std::size_t run = 0; run < run_count; ++run) {
    const lux_styled_run& value = runs[run];
    const std::array<jlong, kRunLongCount> run_long_values = {
        static_cast<jlong>(value.flags),
        static_cast<jlong>(value.foreground_argb),
        static_cast<jlong>(value.background_argb),
        static_cast<jlong>(value.text_size),
        static_cast<jlong>(value.voice_size),
        static_cast<jlong>(value.language_size),
        static_cast<jlong>(value.font_family_size),
        static_cast<jlong>(value.color_size),
        static_cast<jlong>(value.class_count),
        static_cast<jlong>(value.emphasis_style),
        static_cast<jlong>(value.emphasis_symbol),
        static_cast<jlong>(value.emphasis_position),
        static_cast<jlong>(value.emphasis_argb)};
    const std::array<jdouble, kRunDoubleCount> run_double_values = {
        value.timestamp, value.font_size};
    const auto position = static_cast<jsize>(run);
    env->SetLongArrayRegion(run_longs, position * kRunLongCount, kRunLongCount,
                            run_long_values.data());
    env->SetDoubleArrayRegion(run_doubles, position * kRunDoubleCount,
                              kRunDoubleCount, run_double_values.data());
  }
  return NewBytes(env, reinterpret_cast<const char*>(data.data()), data_size);
}

jlongArray AddCue(JNIEnv* env, jclass, jlong handle, jint index,
                  jlongArray longs, jdoubleArray doubles, jlongArray run_longs,
                  jdoubleArray run_doubles, jbyteArray data) {
  if (!CheckArrayLength(env, longs, kCueLongCount) ||
      !CheckArrayLength(env, doubles, kCueDoubleCount) ||
      !CheckArrayLength(env, run_longs, 0) ||
      !CheckArrayLength(env, run_doubles, 0)) {
    return nullptr;
  }
  const jsize run_count = env->GetArrayLength(run_longs) / kRunLongCount;
  std::string bytes;
  if (!CheckArrayLength(env, run_doubles, run_count * kRunDoubleCount) ||
      !CopyBytes(env, data, &bytes)) {
    return nullptr;
  }
  std::array<jlong, kCueLongCount> long_values{};
  std::array<jdouble, kCueDoubleCount> double_values{};
  env->GetLongArrayRegion(longs, 0, kCueLongCount, long_values.data());
  env->GetDoubleArrayRegion(doubles, 0, kCueDoubleCount, double_values.data());
  std::vector<lux_styled_run> runs(static_cast<std::size_t>(run_count));
  for (jsize run = 0; run < run_count; ++run) {
    std::array<jlong, kRunLongCount> run_long_values{};
    std::array<jdouble, kRunDoubleCount> run_double_values{};
    env->GetLongArrayRegion(run_longs, run * kRunLongCount, kRunLongCount,
                            run_long_values.data());
    env->GetDoubleArrayRegion(run_doubles, run * kRunDoubleCount,
                              kRunDoubleCount, run_double_values.data());
    lux_styled_run& value = runs[static_cast<std::size_t>(run)];
    value.flags = static_cast<uint32_t>(run_long_values[0]);
    value.foreground_argb = static_cast<uint32_t>(run_long_values[1]);
    value.background_argb = static_cast<uint32_t>(run_long_values[2]);
    value.text_size = static_cast<uint32_t>(run_long_values[3]);
    value.voice_size = static_cast<uint32_t>(run_long_values[4]);
    value.language_size = static_cast<uint32_t>(run_long_values[5]);
    value.font_family_size = static_cast<uint32_t>(run_long_values[6]);
    value.color_size = static_cast<uint32_t>(run_long_values[7]);
    value.class_count = static_cast<uint32_t>(run_long_values[8]);
    value.emphasis_style = static_cast<uint32_t>(run_long_values[9]);
    value.emphasis_symbol = static_cast<uint32_t>(run_long_values[10]);
    value.emphasis_position = static_cast<uint32_t>(run_long_values[11]);
    value.emphasis_argb = static_cast<uint32_t>(run_long_values[12]);
    value.timestamp = run_double_values[0];
    value.font_size = run_double_values[1];
  }
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return nullptr;
  }
  lux_styled_cue cue{};
  cue.struct_size = sizeof(cue);
  cue.flags = static_cast<uint32_t>(long_values[0]);
  cue.id = static_cast<uint64_t>(long_values[1]);
  cue.ass_placement = static_cast<uint32_t>(long_values[2]);
  cue.region_size = static_cast<uint32_t>(long_values[3]);
  cue.alignment_size = static_cast<uint32_t>(long_values[4]);
  cue.position_alignment_size = static_cast<uint32_t>(long_values[5]);
  cue.line_alignment_size = static_cast<uint32_t>(long_values[6]);
  cue.ruby_annotation_size = static_cast<uint32_t>(long_values[7]);
  cue.start_time = double_values[0];
  cue.end_time = double_values[1];
  cue.line = double_values[2];
  cue.position = double_values[3];
  cue.size = double_values[4];
  cue.fade_in_seconds = double_values[5];
  cue.fade_out_seconds = double_values[6];
  cue.ass_script_height = double_values[7];
  cue.shear_percent = double_values[8];
  cue.run_struct_size = sizeof(lux_styled_run);
  cue.run_count = static_cast<uint32_t>(runs.size());
  uint64_t id = 0;
  uint8_t added = 0;
  if (!Check(env,
             lux_text_track_add_cue(
                 track.get(), &cue, runs.empty() ? nullptr : runs.data(),
                 bytes.empty() ? nullptr
                               : reinterpret_cast<const uint8_t*>(bytes.data()),
                 bytes.size(), &id, &added))) {
    return nullptr;
  }
  return NewLongPair(env, static_cast<jlong>(added), static_cast<jlong>(id));
}

jlongArray AddBitmapCue(JNIEnv* env, jclass, jlong handle, jint index,
                        jlongArray longs, jdoubleArray doubles,
                        jbyteArray rgba) {
  std::string pixels;
  if (!CheckArrayLength(env, longs, kBitmapLongCount) ||
      !CheckArrayLength(env, doubles, kBitmapDoubleCount) ||
      !CopyBytes(env, rgba, &pixels)) {
    return nullptr;
  }
  std::array<jlong, kBitmapLongCount> long_values{};
  std::array<jdouble, kBitmapDoubleCount> double_values{};
  env->GetLongArrayRegion(longs, 0, kBitmapLongCount, long_values.data());
  env->GetDoubleArrayRegion(doubles, 0, kBitmapDoubleCount,
                            double_values.data());
  const ScopedTextTrack track(env, handle, index);
  if (!track.Valid()) {
    return nullptr;
  }
  lux_bitmap_cue cue{};
  cue.struct_size = sizeof(cue);
  cue.flags = static_cast<uint32_t>(long_values[0]);
  cue.id = static_cast<uint64_t>(long_values[1]);
  cue.width = static_cast<uint32_t>(long_values[2]);
  cue.height = static_cast<uint32_t>(long_values[3]);
  cue.start_time = double_values[0];
  cue.end_time = double_values[1];
  cue.region_x_percent = double_values[2];
  cue.region_y_percent = double_values[3];
  cue.region_width_percent = double_values[4];
  cue.region_height_percent = double_values[5];
  uint64_t id = 0;
  uint8_t added = 0;
  if (!Check(env, lux_text_track_add_bitmap_cue(
                      track.get(), &cue,
                      reinterpret_cast<const uint8_t*>(pixels.data()),
                      pixels.size(), &id, &added))) {
    return nullptr;
  }
  return NewLongPair(env, static_cast<jlong>(added), static_cast<jlong>(id));
}

void RemoveCue(JNIEnv* env, jclass, jlong handle, jint index, jlong id) {
  const ScopedTextTrack track(env, handle, index);
  if (track.Valid()) {
    Check(env,
          lux_text_track_remove_cue(track.get(), static_cast<uint64_t>(id)));
  }
}

}

bool RegisterTrackBindings(JNIEnv* env) {
  jclass bindings = env->FindClass("cat/lux/core/LuxNative");
  if (bindings == nullptr) {
    return false;
  }
  const JNINativeMethod methods[] = {
      {"audioTrackCount", "(J)I",
       reinterpret_cast<void*>(&Count<lux_player_audio_track_count>)},
      {"audioTrack", "(JI[I)[B", reinterpret_cast<void*>(&AudioTrack)},
      {"selectAudioTrack", "(J[B)Z",
       reinterpret_cast<void*>(&Select<lux_player_select_audio_track>)},
      {"videoTrackCount", "(J)I",
       reinterpret_cast<void*>(&Count<lux_player_video_track_count>)},
      {"videoTrack", "(JI[J)[B", reinterpret_cast<void*>(&VideoTrack)},
      {"selectVideoTrack", "(J[B)Z",
       reinterpret_cast<void*>(&Select<lux_player_select_video_track>)},
      {"textTrackCount", "(J)I",
       reinterpret_cast<void*>(&Count<lux_player_text_track_count>)},
      {"textTrackInfo", "(JI[I)V", reinterpret_cast<void*>(&TextTrackInfo)},
      {"textTrackString", "(JII)[B", reinterpret_cast<void*>(&TextTrackString)},
      {"setTextTrackMode", "(JII)V",
       reinterpret_cast<void*>(&SetTextTrackMode)},
      {"addTextTrack", "(JI[B[B)I", reinterpret_cast<void*>(&AddTextTrack)},
      {"addTextTrackFromUrl", "(JI[B[B[B)I",
       reinterpret_cast<void*>(&AddTextTrackFromUrl)},
      {"removeTextTrack", "(JI)V", reinterpret_cast<void*>(&RemoveTextTrack)},
      {"activeCueCount", "(JI)I", reinterpret_cast<void*>(&ActiveCueCount)},
      {"activeCue", "(JII[J[D)[B", reinterpret_cast<void*>(&ActiveCue)},
      {"cueCount", "(JI)I", reinterpret_cast<void*>(&CueCount)},
      {"cueSizes", "(JII[I)V", reinterpret_cast<void*>(&CueSizes)},
      {"readCue", "(JII[J[D[J[DI)[B", reinterpret_cast<void*>(&ReadCue)},
      {"addCue", "(JI[J[D[J[D[B)[J", reinterpret_cast<void*>(&AddCue)},
      {"addBitmapCue", "(JI[J[D[B)[J", reinterpret_cast<void*>(&AddBitmapCue)},
      {"removeCue", "(JIJ)V", reinterpret_cast<void*>(&RemoveCue)},
  };
  const jint result = env->RegisterNatives(
      bindings, methods, static_cast<jint>(std::size(methods)));
  env->DeleteLocalRef(bindings);
  return result == JNI_OK;
}

}
