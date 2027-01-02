#include <jni.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "android/instrumented_refusal.h"
#include "penumbra/android/audio_decoder.h"
#include "penumbra/android/audio_sink.h"
#include "penumbra/android/jni_audio_platform.h"
#include "penumbra/android/thread_audio_pacer.h"
#include "penumbra/android/thread_codec_sequence.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/audio_ring.h"

namespace penumbra::android {
namespace {

constexpr uint32_t kTrack = 1;
constexpr int32_t kRate = 48'000;
constexpr size_t kChannels = 2;
constexpr size_t kRingFrames = size_t{10} * kRate;

class Harness final : public DecoderCallbacks {
 public:
  explicit Harness(std::shared_ptr<AudioRing> ring) : ring_(std::move(ring)) {}

  void Load(std::vector<EncodedSample> samples) {
    const std::scoped_lock lock(mutex_);
    samples_ = std::move(samples);
  }

  void Connect(Decoder* decoder) {
    const std::scoped_lock lock(mutex_);
    decoder_ = decoder;
    Feed();
  }

  SeekTicket Rewind() {
    const std::scoped_lock lock(mutex_);
    next_ = 0;
    grant_ = 0;
    decoded_ = 0;
    ended_ = false;
    return ++ticket_;
  }

  absl::Status OnDecoded(DecoderEvent event) override {
    const std::scoped_lock lock(mutex_);
    if (event.ticket != ticket_) {
      return absl::OkStatus();
    }
    if (const auto* needs = std::get_if<NeedsData>(&event.detail)) {
      grant_ = needs->max_samples;
      Feed();
    } else if (const auto* audio =
                   std::get_if<DecodedAudioBuffer>(&event.detail)) {
      Push(*audio);
    } else if (std::holds_alternative<StateChanged>(event.detail)) {
      ended_ = true;
    } else if (const auto* error = std::get_if<PortError>(&event.detail)) {
      error_ = error->status.ToString();
    }
    return absl::OkStatus();
  }

  int64_t Decoded() {
    const std::scoped_lock lock(mutex_);
    return decoded_;
  }

  bool Ended() {
    const std::scoped_lock lock(mutex_);
    return ended_;
  }

  std::string Error() {
    const std::scoped_lock lock(mutex_);
    return error_;
  }

 private:
  void Feed() {
    if (decoder_ == nullptr || grant_ == 0) {
      return;
    }
    const size_t count = std::min<size_t>(
        grant_, samples_.size() - std::min(next_, samples_.size()));
    grant_ = 0;
    const absl::Status status =
        count == 0
            ? decoder_->EndOfStream(ticket_)
            : decoder_->WriteSamples(
                  ticket_, std::span<const EncodedSample>(samples_).subspan(
                               next_, count));
    next_ += count;
    if (!status.ok()) {
      error_ = status.ToString();
    }
  }

  void Push(const DecodedAudioBuffer& audio) {
    if (audio.sample_rate != kRate ||
        audio.channel_count != static_cast<int32_t>(kChannels)) {
      error_ = "unexpected output format";
      return;
    }
    const std::span<const float> samples(
        reinterpret_cast<const float*>(audio.planes.at(0)),
        static_cast<size_t>(audio.frame_count) * kChannels);
    static_cast<void>(ring_->Push(samples, audio.presentation_time,
                                  1'000'000.0 / kRate, 0, false));
    decoded_ += audio.frame_count;
  }

  const std::shared_ptr<AudioRing> ring_;
  std::mutex mutex_;
  std::vector<EncodedSample> samples_;
  Decoder* decoder_ = nullptr;
  SeekTicket ticket_ = 1;
  size_t next_ = 0;
  size_t grant_ = 0;
  int64_t decoded_ = 0;
  bool ended_ = false;
  std::string error_;
};

struct Session {
  std::shared_ptr<AudioRing> ring;
  std::shared_ptr<Harness> harness;
  std::unique_ptr<Decoder> decoder;
  std::unique_ptr<AndroidAudioSink> sink;
};

Session* SessionOf(jlong handle) {
  return reinterpret_cast<Session*>(static_cast<uintptr_t>(handle));
}

std::vector<uint8_t> BytesOf(JNIEnv* env, jbyteArray array) {
  std::vector<uint8_t> bytes(static_cast<size_t>(env->GetArrayLength(array)));
  env->GetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()),
                          reinterpret_cast<jbyte*>(bytes.data()));
  return bytes;
}

std::vector<EncodedSample> SamplesOf(JNIEnv* env, jobjectArray units,
                                     jlongArray presentation_us) {
  const jsize count = env->GetArrayLength(units);
  std::vector<jlong> times(static_cast<size_t>(count));
  env->GetLongArrayRegion(presentation_us, 0, count, times.data());
  std::vector<EncodedSample> samples;
  for (jsize index = 0; index < count; ++index) {
    auto* unit =
        static_cast<jbyteArray>(env->GetObjectArrayElement(units, index));
    EncodedSample sample;
    sample.track_id = kTrack;
    sample.pts = {.value = times[static_cast<size_t>(index)],
                  .time_base = kMicrosecondTimeBase};
    sample.dts = sample.pts;
    sample.key_frame = true;
    sample.data = SharedBytes::Copy(BytesOf(env, unit));
    env->DeleteLocalRef(unit);
    samples.push_back(std::move(sample));
  }
  return samples;
}

}
}

extern "C" {

JNIEXPORT jlong JNICALL Java_cat_lux_core_LuxAudioDecoderTest_nativeStart(
    JNIEnv* env, jobject, jobjectArray units, jlongArray presentation_us,
    jbyteArray config) {
  using namespace penumbra::android;
  auto platform = JniAudioPlatform::Create(env);
  if (!platform.ok()) {
    return Refuse(env, "cannot create the audio platform", platform.status());
  }
  auto session = std::make_unique<Session>();
  session->ring = std::make_shared<penumbra::AudioRing>(
      kChannels, kRingFrames, kRate, false, [] { return int64_t{0}; });
  session->harness = std::make_shared<Harness>(session->ring);
  session->harness->Load(SamplesOf(env, units, presentation_us));
  penumbra::StreamConfig stream;
  stream.info.track_id = kTrack;
  stream.info.codec = penumbra::CodecId::kAac;
  stream.info.aac_framing = penumbra::AacFraming::kRaw;
  stream.info.codec_config = penumbra::SharedBytes::Copy(BytesOf(env, config));
  stream.info.format =
      penumbra::AudioInfo{.sample_rate = kRate,
                          .channel_count = static_cast<int32_t>(kChannels),
                          .channel_mask = 0,
                          .sample_format = penumbra::SampleFormat::kF32};
  auto decoder = AndroidAudioDecoder::Create(
      **platform, std::make_shared<ThreadCodecSequence>(), "", stream, 1,
      session->harness);
  if (!decoder.ok()) {
    session.reset();
    return Refuse(env, "cannot create the audio decoder", decoder.status());
  }
  session->decoder = *std::move(decoder);
  session->sink = std::make_unique<AndroidAudioSink>(
      *platform, std::make_unique<ThreadAudioPacer>());
  const absl::Status started = session->sink->Start(
      std::get<penumbra::AudioInfo>(stream.info.format), session->ring);
  if (!started.ok()) {
    session.reset();
    return Refuse(env, "cannot start the audio sink", started);
  }
  session->harness->Connect(session->decoder.get());
  return static_cast<jlong>(reinterpret_cast<uintptr_t>(session.release()));
}

JNIEXPORT jlong JNICALL
Java_cat_lux_core_LuxAudioDecoderTest_nativeDecodedFrames(JNIEnv*, jobject,
                                                          jlong handle) {
  return penumbra::android::SessionOf(handle)->harness->Decoded();
}

JNIEXPORT jboolean JNICALL Java_cat_lux_core_LuxAudioDecoderTest_nativeDrained(
    JNIEnv*, jobject, jlong handle) {
  auto* session = penumbra::android::SessionOf(handle);
  return static_cast<jboolean>(session->harness->Ended() &&
                               session->ring->BufferedFrames() == 0);
}

JNIEXPORT jlong JNICALL
Java_cat_lux_core_LuxAudioDecoderTest_nativeLatencyMicros(JNIEnv*, jobject,
                                                          jlong handle) {
  const auto latency =
      penumbra::android::SessionOf(handle)->sink->GetOutputLatency();
  return latency.ok() && latency->is_finite() ? latency->InMicroseconds() : -1;
}

JNIEXPORT jstring JNICALL Java_cat_lux_core_LuxAudioDecoderTest_nativeError(
    JNIEnv* env, jobject, jlong handle) {
  return env->NewStringUTF(
      penumbra::android::SessionOf(handle)->harness->Error().c_str());
}

JNIEXPORT jboolean JNICALL Java_cat_lux_core_LuxAudioDecoderTest_nativeFlush(
    JNIEnv*, jobject, jlong handle) {
  auto* session = penumbra::android::SessionOf(handle);
  session->ring->Clear();
  if (!session->sink->Flush().ok()) {
    return JNI_FALSE;
  }
  const penumbra::SeekTicket ticket = session->harness->Rewind();
  return static_cast<jboolean>(session->decoder->Flush(ticket).ok());
}

JNIEXPORT void JNICALL Java_cat_lux_core_LuxAudioDecoderTest_nativeStop(
    JNIEnv*, jobject, jlong handle) {
  const std::unique_ptr<penumbra::android::Session> session(
      penumbra::android::SessionOf(handle));
  static_cast<void>(session->sink->Stop());
  static_cast<void>(session->decoder->Stop());
}
}
