#include "penumbra/android/jni_audio_platform.h"

#include <jni.h>

#include <array>
#include <cstdint>
#include <ctime>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/jni_support.h"

namespace penumbra::android {

struct JniAudioPlatform::Bindings {
  JavaVM* vm = nullptr;
  jclass codec = nullptr;
  jclass track = nullptr;
  jclass byte_array = nullptr;
  jmethodID codec_create = nullptr;
  jmethodID codec_start = nullptr;
  jmethodID codec_queue_input = nullptr;
  jmethodID codec_flush = nullptr;
  jmethodID codec_release = nullptr;
  jmethodID track_create = nullptr;
  jmethodID track_buffer_frames = nullptr;
  jmethodID track_play = nullptr;
  jmethodID track_write = nullptr;
  jmethodID track_head = nullptr;
  jmethodID track_timestamp = nullptr;
  jmethodID track_underruns = nullptr;
  jmethodID track_take_route_change = nullptr;
  jmethodID track_release = nullptr;

  Bindings() = default;
  Bindings(const Bindings&) = delete;
  Bindings& operator=(const Bindings&) = delete;
  ~Bindings();
};

namespace {

using jni::Detached;
using jni::GlobalClass;
using jni::HandleOf;
using jni::LocalFrame;
using jni::Native;
using jni::Threw;

constexpr jint kOk = 0;
constexpr jint kTransient = 1;
constexpr jint kDeadObject = -6;
constexpr int64_t kNanosecondsPerSecond = 1'000'000'000;

absl::Status CodecStatus(JNIEnv* env, jint result, std::string_view call) {
  if (!Threw(env) && result == kOk) {
    return absl::OkStatus();
  }
  const std::string text = "MediaCodec " + std::string(call) + " failed";
  return result == kTransient ? absl::UnavailableError(text)
                              : absl::InternalError(text);
}

struct ListenerBox {
  std::weak_ptr<AudioCodecListener> listener;
};

std::shared_ptr<AudioCodecListener> ListenerOf(jlong handle) {
  return reinterpret_cast<ListenerBox*>(static_cast<uintptr_t>(handle))
      ->listener.lock();
}

void OnInput(JNIEnv*, jobject, jlong handle, jlong epoch, jint index) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnInputAvailable(static_cast<uint64_t>(epoch), index);
  }
}

void OnOutput(JNIEnv* env, jobject, jlong handle, jlong epoch,
              jlong presentation_us, jint sample_rate, jint channel_count,
              jint channel_mask, jboolean float_samples, jbyteArray data,
              jboolean end_of_stream) {
  const auto listener = ListenerOf(handle);
  if (listener == nullptr) {
    return;
  }
  AudioCodecOutput output;
  output.presentation_us = presentation_us;
  output.sample_rate = sample_rate;
  output.channel_count = channel_count;
  output.channel_mask = static_cast<uint32_t>(channel_mask);
  output.float_samples = float_samples == JNI_TRUE;
  output.end_of_stream = end_of_stream == JNI_TRUE;
  if (data != nullptr) {
    output.data.resize(static_cast<size_t>(env->GetArrayLength(data)));
    env->GetByteArrayRegion(data, 0, static_cast<jsize>(output.data.size()),
                            reinterpret_cast<jbyte*>(output.data.data()));
    if (Threw(env)) {
      return;
    }
  }
  listener->OnOutput(static_cast<uint64_t>(epoch), std::move(output));
}

void OnError(JNIEnv*, jobject, jlong handle, jboolean transient) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnCodecError(absl::InternalError("MediaCodec reported an error"),
                           transient == JNI_TRUE);
  }
}

class JniAudioCodec final : public AudioCodec {
 public:
  JniAudioCodec(std::shared_ptr<const JniAudioPlatform::Bindings> bindings,
                jobject codec, std::unique_ptr<ListenerBox> box)
      : bindings_(std::move(bindings)), codec_(codec), box_(std::move(box)) {}
  JniAudioCodec(const JniAudioCodec&) = delete;
  JniAudioCodec& operator=(const JniAudioCodec&) = delete;
  ~JniAudioCodec() override {
    const LocalFrame frame(bindings_->vm);
    if (JNIEnv* env = frame.env(); env != nullptr) {
      env->CallVoidMethod(codec_, bindings_->codec_release);
      (void)Threw(env);
      env->DeleteGlobalRef(codec_);
    }
  }

  absl::Status Start() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    return CodecStatus(env, env->CallIntMethod(codec_, bindings_->codec_start),
                       "start");
  }

  absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                          int64_t presentation_us,
                          bool end_of_stream) override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    jobject buffer = nullptr;
    if (!data.empty()) {
      buffer = env->NewDirectByteBuffer(const_cast<uint8_t*>(data.data()),
                                        static_cast<jlong>(data.size()));
      if (Threw(env) || buffer == nullptr) {
        return absl::ResourceExhaustedError("cannot wrap the input sample");
      }
    }
    return CodecStatus(
        env,
        env->CallIntMethod(codec_, bindings_->codec_queue_input, index, buffer,
                           static_cast<jlong>(presentation_us),
                           static_cast<jboolean>(end_of_stream)),
        "queueInput");
  }

  absl::Status Flush(uint64_t epoch) override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    return CodecStatus(env,
                       env->CallIntMethod(codec_, bindings_->codec_flush,
                                          static_cast<jlong>(epoch)),
                       "flush");
  }

 private:
  const std::shared_ptr<const JniAudioPlatform::Bindings> bindings_;
  jobject codec_;
  std::unique_ptr<ListenerBox> box_;
};

class JniAudioTrack final : public AudioOutputTrack {
 public:
  JniAudioTrack(std::shared_ptr<const JniAudioPlatform::Bindings> bindings,
                jobject track, jlongArray stamp, int32_t buffer_frames,
                int32_t channel_count)
      : bindings_(std::move(bindings)),
        track_(track),
        stamp_(stamp),
        buffer_frames_(buffer_frames),
        channel_count_(channel_count) {}
  JniAudioTrack(const JniAudioTrack&) = delete;
  JniAudioTrack& operator=(const JniAudioTrack&) = delete;
  ~JniAudioTrack() override {
    const LocalFrame frame(bindings_->vm);
    if (JNIEnv* env = frame.env(); env != nullptr) {
      env->CallVoidMethod(track_, bindings_->track_release);
      (void)Threw(env);
      env->DeleteGlobalRef(stamp_);
      env->DeleteGlobalRef(track_);
    }
  }

  [[nodiscard]] int32_t BufferFrames() const override { return buffer_frames_; }

  absl::Status Play() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    const jboolean playing =
        env->CallBooleanMethod(track_, bindings_->track_play);
    if (Threw(env) || playing != JNI_TRUE) {
      return absl::UnavailableError("AudioTrack did not start");
    }
    return absl::OkStatus();
  }

  absl::StatusOr<int32_t> Write(std::span<const float> interleaved) override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    jobject buffer =
        env->NewDirectByteBuffer(const_cast<float*>(interleaved.data()),
                                 static_cast<jlong>(interleaved.size_bytes()));
    if (Threw(env) || buffer == nullptr) {
      return absl::ResourceExhaustedError("cannot wrap the samples");
    }
    const jint written =
        env->CallIntMethod(track_, bindings_->track_write, buffer);
    if (Threw(env)) {
      return absl::InternalError("AudioTrack write threw");
    }
    if (written == kDeadObject) {
      return absl::UnavailableError("the AudioTrack is dead");
    }
    if (written < 0) {
      return absl::InternalError("AudioTrack write failed");
    }
    return written / static_cast<jint>(sizeof(float)) / channel_count_;
  }

  uint32_t PlaybackHead() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return 0;
    }
    const jint head = env->CallIntMethod(track_, bindings_->track_head);
    return Threw(env) ? 0 : static_cast<uint32_t>(head);
  }

  std::optional<AudioTrackTimestamp> Timestamp() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return std::nullopt;
    }
    const jboolean valid =
        env->CallBooleanMethod(track_, bindings_->track_timestamp, stamp_);
    if (Threw(env) || valid != JNI_TRUE) {
      return std::nullopt;
    }
    std::array<jlong, 2> values{};
    env->GetLongArrayRegion(stamp_, 0, static_cast<jsize>(values.size()),
                            values.data());
    if (Threw(env)) {
      return std::nullopt;
    }
    return AudioTrackTimestamp{.frames = values[0], .nanoseconds = values[1]};
  }

  int64_t Underruns() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return 0;
    }
    const jint count = env->CallIntMethod(track_, bindings_->track_underruns);
    return Threw(env) ? 0 : count;
  }

  bool TakeRouteChange() override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return false;
    }
    const jboolean changed =
        env->CallBooleanMethod(track_, bindings_->track_take_route_change);
    return !Threw(env) && changed == JNI_TRUE;
  }

 private:
  const std::shared_ptr<const JniAudioPlatform::Bindings> bindings_;
  jobject track_;
  jlongArray stamp_;
  const int32_t buffer_frames_;
  const int32_t channel_count_;
};

bool Resolve(JNIEnv* env, JniAudioPlatform::Bindings& bindings) {
  bindings.codec = GlobalClass(env, "cat/lux/port/LuxAudioCodec");
  bindings.track = GlobalClass(env, "cat/lux/port/LuxAudioTrack");
  bindings.byte_array = GlobalClass(env, "[B");
  if (bindings.codec == nullptr || bindings.track == nullptr ||
      bindings.byte_array == nullptr) {
    return false;
  }
  const auto method = [env](jclass type, const char* name,
                            const char* signature) -> jmethodID {
    jmethodID id = env->GetMethodID(type, name, signature);
    return Threw(env) ? nullptr : id;
  };
  const auto factory = [env](jclass type, const char* name,
                             const char* signature) -> jmethodID {
    jmethodID id = env->GetStaticMethodID(type, name, signature);
    return Threw(env) ? nullptr : id;
  };
  bindings.codec_create =
      factory(bindings.codec, "create",
              "(Ljava/lang/String;Ljava/lang/String;IIZ[[BJ)"
              "Lcat/lux/port/LuxAudioCodec;");
  bindings.codec_start = method(bindings.codec, "start", "()I");
  bindings.codec_queue_input =
      method(bindings.codec, "queueInput", "(ILjava/nio/ByteBuffer;JZ)I");
  bindings.codec_flush = method(bindings.codec, "flush", "(J)I");
  bindings.codec_release = method(bindings.codec, "release", "()V");
  bindings.track_create =
      factory(bindings.track, "create", "(II)Lcat/lux/port/LuxAudioTrack;");
  bindings.track_buffer_frames =
      method(bindings.track, "getBufferFrames", "()I");
  bindings.track_play = method(bindings.track, "play", "()Z");
  bindings.track_write =
      method(bindings.track, "write", "(Ljava/nio/ByteBuffer;)I");
  bindings.track_head = method(bindings.track, "head", "()I");
  bindings.track_timestamp = method(bindings.track, "timestamp", "([J)Z");
  bindings.track_underruns = method(bindings.track, "underruns", "()I");
  bindings.track_take_route_change =
      method(bindings.track, "takeRouteChange", "()Z");
  bindings.track_release = method(bindings.track, "release", "()V");
  for (jmethodID id :
       {bindings.codec_create, bindings.codec_start, bindings.codec_queue_input,
        bindings.codec_flush, bindings.codec_release, bindings.track_create,
        bindings.track_buffer_frames, bindings.track_play, bindings.track_write,
        bindings.track_head, bindings.track_timestamp, bindings.track_underruns,
        bindings.track_take_route_change, bindings.track_release}) {
    if (id == nullptr) {
      return false;
    }
  }
  const std::array natives{
      Native("nativeOnInput", "(JJI)V", reinterpret_cast<void*>(&OnInput)),
      Native("nativeOnOutput", "(JJJIIIZ[BZ)V",
             reinterpret_cast<void*>(&OnOutput)),
      Native("nativeOnError", "(JZ)V", reinterpret_cast<void*>(&OnError))};
  const bool registered =
      env->RegisterNatives(bindings.codec, natives.data(),
                           static_cast<jint>(natives.size())) == JNI_OK;
  return !Threw(env) && registered;
}

jobjectArray ToArrays(JNIEnv* env, jclass byte_array,
                      const std::vector<std::vector<uint8_t>>& data) {
  jobjectArray arrays =
      env->NewObjectArray(static_cast<jsize>(data.size()), byte_array, nullptr);
  if (arrays == nullptr) {
    return nullptr;
  }
  for (size_t index = 0; index < data.size(); ++index) {
    const auto size = static_cast<jsize>(data[index].size());
    jbyteArray bytes = env->NewByteArray(size);
    if (bytes == nullptr) {
      return nullptr;
    }
    env->SetByteArrayRegion(bytes, 0, size,
                            reinterpret_cast<const jbyte*>(data[index].data()));
    env->SetObjectArrayElement(arrays, static_cast<jsize>(index), bytes);
    env->DeleteLocalRef(bytes);
  }
  return arrays;
}

}

JniAudioPlatform::Bindings::~Bindings() {
  if (vm == nullptr) {
    return;
  }
  const LocalFrame frame(vm);
  if (JNIEnv* env = frame.env(); env != nullptr) {
    for (jclass type : {codec, track, byte_array}) {
      if (type != nullptr) {
        env->DeleteGlobalRef(type);
      }
    }
  }
}

absl::StatusOr<std::shared_ptr<JniAudioPlatform>> JniAudioPlatform::Create(
    JNIEnv* env) {
  auto bindings = std::make_shared<Bindings>();
  if (env->GetJavaVM(&bindings->vm) != JNI_OK || !Resolve(env, *bindings)) {
    return absl::UnavailableError(
        "the Android audio classes are not available");
  }
  return std::shared_ptr<JniAudioPlatform>(
      new JniAudioPlatform(std::move(bindings)));
}

JniAudioPlatform::JniAudioPlatform(std::shared_ptr<const Bindings> bindings)
    : bindings_(std::move(bindings)) {}

absl::StatusOr<std::unique_ptr<AudioCodec>> JniAudioPlatform::CreateCodec(
    const AudioCodecSetup& setup, std::weak_ptr<AudioCodecListener> listener) {
  const LocalFrame frame(bindings_->vm);
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return Detached();
  }
  auto box = std::make_unique<ListenerBox>(ListenerBox{std::move(listener)});
  jstring name = env->NewStringUTF(setup.decoder_name.c_str());
  jstring mime = env->NewStringUTF(setup.mime.c_str());
  jobjectArray data =
      ToArrays(env, bindings_->byte_array, setup.codec_specific_data);
  if (Threw(env) || name == nullptr || mime == nullptr || data == nullptr) {
    return absl::ResourceExhaustedError("cannot describe the codec to Java");
  }
  jobject created = env->CallStaticObjectMethod(
      bindings_->codec, bindings_->codec_create, name, mime,
      static_cast<jint>(setup.sample_rate),
      static_cast<jint>(setup.channel_count), static_cast<jboolean>(setup.adts),
      data, HandleOf(box.get()));
  if (Threw(env) || created == nullptr) {
    return absl::InternalError("cannot configure a decoder for " + setup.mime);
  }
  return std::make_unique<JniAudioCodec>(bindings_, env->NewGlobalRef(created),
                                         std::move(box));
}

absl::StatusOr<std::unique_ptr<AudioOutputTrack>> JniAudioPlatform::CreateTrack(
    const AudioTrackConfig& config) {
  const LocalFrame frame(bindings_->vm);
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return Detached();
  }
  jobject created =
      env->CallStaticObjectMethod(bindings_->track, bindings_->track_create,
                                  static_cast<jint>(config.sample_rate),
                                  static_cast<jint>(config.channel_count));
  if (Threw(env) || created == nullptr) {
    return absl::UnavailableError("cannot open an AudioTrack");
  }
  const jint buffer_frames =
      env->CallIntMethod(created, bindings_->track_buffer_frames);
  jlongArray stamp = env->NewLongArray(2);
  if (Threw(env) || stamp == nullptr || buffer_frames <= 0) {
    env->CallVoidMethod(created, bindings_->track_release);
    (void)Threw(env);
    return absl::UnavailableError("the AudioTrack has no buffer");
  }
  return std::make_unique<JniAudioTrack>(
      bindings_, env->NewGlobalRef(created),
      static_cast<jlongArray>(env->NewGlobalRef(stamp)), buffer_frames,
      config.channel_count);
}

int64_t JniAudioPlatform::NowNanoseconds() const {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<int64_t>(now.tv_sec) * kNanosecondsPerSecond + now.tv_nsec;
}

}
