#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "android/instrumented_refusal.h"
#include "penumbra/android/jni_video_platform.h"
#include "penumbra/android/thread_codec_sequence.h"
#include "penumbra/android/video_decoder.h"
#include "penumbra/android/video_output.h"
#include "penumbra/android/video_sink.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

constexpr uint32_t kTrack = 1;
constexpr auto kConsumerPatience = std::chrono::milliseconds(500);

class Harness final : public DecoderCallbacks, public VideoFrameSource {
 public:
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
    std::deque<DecodedVideoFrame> discarded;
    const std::scoped_lock lock(mutex_);
    discarded.swap(frames_);
    hold_until_.reset();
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
    } else if (auto* frame = std::get_if<DecodedVideoFrame>(&event.detail)) {
      ++decoded_;
      frames_.push_back(std::move(*frame));
    } else if (std::holds_alternative<StateChanged>(event.detail)) {
      ended_ = true;
    } else if (const auto* error = std::get_if<PortError>(&event.detail)) {
      error_ = error->status.ToString();
    }
    return absl::OkStatus();
  }

  void Watch(bool watched) {
    const std::scoped_lock lock(mutex_);
    watched_ = watched;
    hold_until_.reset();
  }

  void Consumed() {
    const std::scoped_lock lock(mutex_);
    hold_until_.reset();
  }

  std::optional<DecodedVideoFrame> TakeDueFrame(MediaTime) noexcept override {
    const std::scoped_lock lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (frames_.empty() || (hold_until_.has_value() && now < *hold_until_)) {
      return std::nullopt;
    }
    if (watched_) {
      hold_until_ = now + kConsumerPatience;
    }
    std::optional<DecodedVideoFrame> frame = std::move(frames_.front());
    frames_.pop_front();
    return frame;
  }

  int Decoded() {
    const std::scoped_lock lock(mutex_);
    return decoded_;
  }

  bool Finished() {
    const std::scoped_lock lock(mutex_);
    return ended_ && frames_.empty();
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
    const size_t count = std::min(grant_, samples_.size() - next_);
    grant_ = 0;
    absl::Status status;
    if (count == 0) {
      status = decoder_->EndOfStream(ticket_);
    } else {
      status = decoder_->WriteSamples(ticket_, {&samples_[next_], count});
      next_ += count;
    }
    if (!status.ok()) {
      error_ = status.ToString();
    }
  }

  std::mutex mutex_;
  std::vector<EncodedSample> samples_;
  std::deque<DecodedVideoFrame> frames_;
  std::string error_;
  Decoder* decoder_ = nullptr;
  SeekTicket ticket_ = 1;
  size_t next_ = 0;
  size_t grant_ = 0;
  int decoded_ = 0;
  bool ended_ = false;
  bool watched_ = false;
  std::optional<std::chrono::steady_clock::time_point> hold_until_;
};

struct Session {
  std::shared_ptr<AndroidVideoOutput> output;
  std::shared_ptr<Harness> harness = std::make_shared<Harness>();
  std::unique_ptr<Decoder> decoder;
  std::unique_ptr<AndroidVideoSink> sink;
};

Session& SessionOf(jlong handle) {
  return *reinterpret_cast<Session*>(static_cast<uintptr_t>(handle));
}

std::string ToString(JNIEnv* env, jstring text) {
  const char* characters = env->GetStringUTFChars(text, nullptr);
  std::string result(characters);
  env->ReleaseStringUTFChars(text, characters);
  return result;
}

std::vector<uint8_t> ToBytes(JNIEnv* env, jbyteArray array) {
  std::vector<uint8_t> bytes(static_cast<size_t>(env->GetArrayLength(array)));
  env->GetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()),
                          reinterpret_cast<jbyte*>(bytes.data()));
  return bytes;
}

absl::Status Attach(JNIEnv* env, AndroidVideoOutput& output, jobject surface) {
  if (surface == nullptr) {
    return output.SetWindow(nullptr);
  }
  ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
  if (window == nullptr) {
    return absl::InvalidArgumentError("the surface has no native window");
  }
  const absl::Status status = output.SetWindow(window);
  ANativeWindow_release(window);
  return status;
}

std::vector<EncodedSample> ToSamples(JNIEnv* env, jobjectArray units,
                                     jlongArray presentation_us,
                                     jbooleanArray key_frames) {
  const jsize count = env->GetArrayLength(units);
  std::vector<jlong> times(static_cast<size_t>(count));
  std::vector<jboolean> keys(static_cast<size_t>(count));
  env->GetLongArrayRegion(presentation_us, 0, count, times.data());
  env->GetBooleanArrayRegion(key_frames, 0, count, keys.data());
  std::vector<EncodedSample> samples;
  for (jsize index = 0; index < count; ++index) {
    auto* unit =
        static_cast<jbyteArray>(env->GetObjectArrayElement(units, index));
    EncodedSample sample;
    sample.track_id = kTrack;
    sample.data = SharedBytes::Adopt(ToBytes(env, unit));
    sample.pts = {.value = times[static_cast<size_t>(index)],
                  .time_base = kMicrosecondTimeBase};
    sample.dts = sample.pts;
    sample.key_frame = keys[static_cast<size_t>(index)] == JNI_TRUE;
    samples.push_back(std::move(sample));
    env->DeleteLocalRef(unit);
  }
  return samples;
}

}
}

extern "C" JNIEXPORT jlong JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeCreate(
    JNIEnv* env, jobject, jstring decoder_name, jobject surface,
    jobjectArray units, jlongArray presentation_us, jbooleanArray key_frames,
    jbyteArray codec_config, jint width, jint height) {
  using penumbra::android::Refuse;
  using penumbra::android::Session;
  auto platform = penumbra::android::JniVideoPlatform::Create(env);
  if (!platform.ok()) {
    return Refuse(env, "cannot create the video platform", platform.status());
  }
  auto vsync = (*platform)->CreateVsyncSource();
  if (!vsync.ok()) {
    return Refuse(env, "cannot create the vsync source", vsync.status());
  }
  auto session = std::make_unique<Session>();
  session->output = std::make_shared<penumbra::android::AndroidVideoOutput>(
      *platform, std::make_shared<penumbra::android::ThreadCodecSequence>());
  const absl::Status attached =
      penumbra::android::Attach(env, *session->output, surface);
  if (!attached.ok()) {
    session.reset();
    return Refuse(env, "cannot attach the surface", attached);
  }
  session->harness->Watch(surface != nullptr);
  session->harness->Load(
      penumbra::android::ToSamples(env, units, presentation_us, key_frames));
  penumbra::StreamConfig config;
  config.info.track_id = penumbra::android::kTrack;
  config.info.codec = penumbra::CodecId::kH264;
  config.info.codec_config = penumbra::SharedBytes::Adopt(
      penumbra::android::ToBytes(env, codec_config));
  config.info.nal_unit_framing = penumbra::NalUnitFraming::kAnnexB;
  penumbra::VideoInfo video;
  video.coded_width = width;
  video.coded_height = height;
  config.info.format = video;
  config.output_mode = penumbra::OutputMode::kPunchOut;
  auto decoder = penumbra::android::AndroidVideoDecoder::Create(
      session->output, penumbra::android::ToString(env, decoder_name), config,
      1, session->harness);
  if (!decoder.ok()) {
    session.reset();
    return Refuse(env, "cannot create the video decoder", decoder.status());
  }
  session->decoder = *std::move(decoder);
  session->sink = std::make_unique<penumbra::android::AndroidVideoSink>(
      *std::move(vsync), session->output);
  video.frame_rate = penumbra::Rational::Of(30, 1);
  session->sink->SetVideoInfo(video);
  const absl::Status started = session->sink->Start(session->harness);
  if (!started.ok()) {
    session.reset();
    return Refuse(env, "cannot start the video sink", started);
  }
  session->harness->Connect(session->decoder.get());
  return static_cast<jlong>(reinterpret_cast<uintptr_t>(session.release()));
}

extern "C" JNIEXPORT jboolean JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeSetSurface(JNIEnv* env, jobject,
                                                       jlong handle,
                                                       jobject surface) {
  auto& session = penumbra::android::SessionOf(handle);
  session.harness->Watch(surface != nullptr);
  return penumbra::android::Attach(env, *session.output, surface).ok()
             ? JNI_TRUE
             : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeConsumed(JNIEnv*, jobject,
                                                     jlong handle) {
  penumbra::android::SessionOf(handle).harness->Consumed();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeRestart(JNIEnv*, jobject,
                                                    jlong handle) {
  auto& session = penumbra::android::SessionOf(handle);
  const penumbra::SeekTicket ticket = session.harness->Rewind();
  return session.decoder->Flush(ticket).ok() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeDecoded(JNIEnv*, jobject,
                                                    jlong handle) {
  return penumbra::android::SessionOf(handle).harness->Decoded();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeFinished(JNIEnv*, jobject,
                                                     jlong handle) {
  return penumbra::android::SessionOf(handle).harness->Finished() ? JNI_TRUE
                                                                  : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeError(JNIEnv* env, jobject,
                                                  jlong handle) {
  return env->NewStringUTF(
      penumbra::android::SessionOf(handle).harness->Error().c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_cat_lux_core_LuxVideoDecoderTest_nativeDestroy(JNIEnv*, jobject,
                                                    jlong handle) {
  const std::unique_ptr<penumbra::android::Session> session(
      &penumbra::android::SessionOf(handle));
  (void)session->sink->Stop();
  (void)session->decoder->Stop();
  (void)session->output->SetWindow(nullptr);
  session->harness->Rewind();
}
