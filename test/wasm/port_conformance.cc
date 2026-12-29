#include <emscripten/em_js.h>
#include <emscripten/em_macros.h>
#include <emscripten/emscripten.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <ios>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/cleanup/cleanup.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/web/emscripten_frame_output.h"
#include "penumbra/web/emscripten_media_output.h"
#include "penumbra/web/fetch_http_transport.h"
#include "penumbra/web/port/web_port.h"
#include "penumbra_conformance/conformance.h"
#include "penumbra_conformance/port_harness.h"
#include "penumbra_conformance/report.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/mkv_demuxer.h"

namespace penumbra::conformance {
namespace {

EM_JS(void, OfferOutputs, (int output_path),
      { Module.offerOutputs(output_path); });

EM_JS(void, ReleaseOutputs, (), { Module.releaseOutputs(); });

EM_JS(char*, DescribeAudioWorklet, (), {
  const describe = globalThis.describeLuxAudio;
  return stringToNewUTF8(describe ? describe() : "");
});

EM_ASYNC_JS(char*, RegisterHttpFixture,
            (int status, const char* bytes, size_t size, bool unreachable,
             bool ranged),
            {
              const url = await Module.registerHttpFixture(
                  status, Array.from(HEAPU8.subarray(bytes, bytes + size)),
                  Boolean(unreachable), Boolean(ranged));
              return stringToNewUTF8(url);
            });

constexpr int kMsePath = 1;
constexpr int kWebCodecsPath = 2;
constexpr size_t kShortVideoSamples = 6;
constexpr size_t kShortAudioSamples = 30;
constexpr size_t kDecoderAudioSamples = 6;
constexpr size_t kSamplesPerTruncationGroup = 2;
constexpr int64_t kTruncationGapSeconds = 1;
constexpr int32_t kOpusPacketFrames = 960;

class Collector final : public umbra::demux::DemuxerOutput {
 public:
  void OnStreams(std::vector<StreamInfo> declared) override {
    streams = std::move(declared);
  }
  void OnMetadataStream(
      [[maybe_unused]] const umbra::demux::MetadataStreamInfo& info) override {}
  void OnSeekMap([[maybe_unused]] std::shared_ptr<const umbra::demux::SeekMap>
                     map) override {}
  void OnSample(EncodedSample sample) override {
    samples.push_back(std::move(sample));
  }
  void OnTimedMetadata(
      [[maybe_unused]] umbra::demux::TimedMetadataItem item) override {}
  void OnProducerReferenceTime(
      [[maybe_unused]] const umbra::demux::ProducerReferenceTime& reference)
      override {}

  std::vector<StreamInfo> streams;
  std::vector<EncodedSample> samples;
};

struct Clip {
  StreamInfo video;
  StreamInfo audio;
  std::vector<EncodedSample> video_samples;
  std::vector<EncodedSample> audio_samples;
};

constexpr int kClipRepeats = 3;
constexpr int64_t kClipPeriodSeconds = 2;

void Delay(EncodedSample& sample, int64_t seconds) {
  const int64_t offset = seconds * sample.pts.time_base.denominator() /
                         sample.pts.time_base.numerator();
  sample.pts.value += offset;
  if (sample.dts.is_known()) {
    sample.dts.value += offset;
  }
}

void Repeat(std::vector<EncodedSample>& samples) {
  const std::vector<EncodedSample> once = samples;
  for (int repeat = 1; repeat < kClipRepeats; ++repeat) {
    for (EncodedSample sample : once) {
      Delay(sample, repeat * kClipPeriodSeconds);
      samples.push_back(std::move(sample));
    }
  }
}

absl::StatusOr<Clip> ReadClip() {
  std::ifstream file("/fixtures/webm_vp9_opus.webm", std::ios::binary);
  if (!file.good()) {
    return absl::NotFoundError("the conformance clip is missing");
  }
  const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file),
                                   std::istreambuf_iterator<char>()};
  Collector collector;
  umbra::demux::MatroskaDemuxer demuxer(collector);
  demuxer.SetSourceInfo(bytes.size(), false);
  if (absl::Status status = demuxer.Append(0, SharedBytes::Copy(bytes));
      !status.ok()) {
    return status;
  }
  demuxer.EndOfInput();
  while (true) {
    auto step = demuxer.Step();
    if (!step.ok()) {
      return step.status();
    }
    if (step->kind == umbra::demux::StepKind::kEndOfStream) {
      break;
    }
  }
  Clip clip;
  for (const StreamInfo& stream : collector.streams) {
    (stream.type() == StreamType::kVideo ? clip.video : clip.audio) = stream;
  }
  for (EncodedSample& sample : collector.samples) {
    const bool video = sample.track_id == clip.video.track_id;
    sample.track_id = video ? kVideoTrack : kAudioTrack;
    (video ? clip.video_samples : clip.audio_samples)
        .push_back(std::move(sample));
  }
  clip.video.track_id = kVideoTrack;
  clip.audio.track_id = kAudioTrack;
  if (clip.video_samples.empty() || clip.audio_samples.empty()) {
    return absl::InvalidArgumentError("the conformance clip lacks a track");
  }
  Repeat(clip.video_samples);
  Repeat(clip.audio_samples);
  return clip;
}

MediaTime EndOf(const std::vector<EncodedSample>& samples) {
  MediaTime end = MediaTime::Zero();
  for (const EncodedSample& sample : samples) {
    const auto start = ToMediaTime(sample.pts, Rounding::kNearest);
    const auto duration = ToTimeDelta(sample.duration, Rounding::kNearest);
    if (start.has_value() && duration.has_value() && *start + *duration > end) {
      end = *start + *duration;
    }
  }
  return end;
}

absl::StatusOr<std::vector<MediaTime>> PresentationTimes(
    const std::vector<EncodedSample>& samples) {
  std::vector<MediaTime> times;
  times.reserve(samples.size());
  for (const EncodedSample& sample : samples) {
    const auto time = ToMediaTime(sample.pts, Rounding::kNearest);
    if (!time.has_value()) {
      return absl::InvalidArgumentError(
          "the decoder fixture lacks a timestamp");
    }
    times.push_back(*time);
  }
  std::ranges::sort(times);
  return times;
}

class HostRunner final : public ControlTaskRunner {
 public:
  explicit HostRunner(std::shared_ptr<ControlTaskRunner> runner)
      : runner_(std::move(runner)) {}

  absl::Status PostTask(Task task, absl::Duration delay) override {
    return runner_->PostTask(std::move(task), delay);
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

 private:
  std::shared_ptr<ControlTaskRunner> runner_;
};

class BrowserHarness final : public PortHarness {
 public:
  BrowserHarness(std::unique_ptr<Port> port, int output_path)
      : port_(std::move(port)), output_path_(output_path) {}

  BrowserHarness(const BrowserHarness&) = delete;
  BrowserHarness& operator=(const BrowserHarness&) = delete;

  ~BrowserHarness() override {
    port_.reset();
    ReleaseOutputs();
  }

  Port& UnderTest() override { return *port_; }

  absl::Status InjectError(Player& player, const PortError& error) override {
    return web::InjectPlayerErrorForTesting(player, error);
  }

  bool YieldToHost() override {
    emscripten_sleep(1);
    return true;
  }

  std::string DescribeOutput() override {
    const std::unique_ptr<char, decltype(&std::free)> description(
        DescribeAudioWorklet(), &std::free);
    return description.get();
  }

  void AdaptPlayerConfig(PlayerConfig& config) override {
    const auto clip = ReadClip();
    if (!clip.ok()) {
      ADD_FAILURE() << clip.status();
      return;
    }
    for (StreamConfig& stream : config.streams) {
      const StreamType type = stream.info.type();
      const bool media = type == StreamType::kVideo
                             ? stream.info.codec == CodecId::kH264
                             : stream.info.codec == CodecId::kAac;
      if (!media) {
        continue;
      }
      const uint32_t track = stream.info.track_id;
      const Rational time_base = stream.info.time_base;
      stream.info = type == StreamType::kVideo ? clip->video : clip->audio;
      stream.info.track_id = track;
      stream.info.time_base = time_base;
    }
  }

  absl::StatusOr<DecoderVideoFixture> LoadDecoderVideoFixture() override {
    auto clip = ReadClip();
    if (!clip.ok()) {
      return clip.status();
    }
    Shorten(clip->video_samples, kShortVideoSamples);
    auto times = PresentationTimes(clip->video_samples);
    if (!times.ok()) {
      return times.status();
    }
    const auto& video = std::get<VideoInfo>(clip->video.format);
    DecoderVideoFixture fixture;
    fixture.config.info = clip->video;
    fixture.config.output_mode = OutputMode::kTexture;
    fixture.samples = std::move(clip->video_samples);
    fixture.presentation_times = *std::move(times);
    fixture.width =
        video.display_width > 0 ? video.display_width : video.coded_width;
    fixture.height =
        video.display_height > 0 ? video.display_height : video.coded_height;
    fixture.format = PixelFormat::kOpaque;
    return fixture;
  }

  absl::StatusOr<DecoderAudioFixture> LoadDecoderAudioFixture() override {
    auto clip = ReadClip();
    if (!clip.ok()) {
      return clip.status();
    }
    clip->audio_samples.erase(clip->audio_samples.begin());
    Shorten(clip->audio_samples, kDecoderAudioSamples);
    auto times = PresentationTimes(clip->audio_samples);
    if (!times.ok()) {
      return times.status();
    }
    const auto& audio = std::get<AudioInfo>(clip->audio.format);
    DecoderAudioFixture fixture;
    fixture.config.info = clip->audio;
    fixture.samples = std::move(clip->audio_samples);
    fixture.presentation_times = *std::move(times);
    fixture.frame_counts.assign(fixture.samples.size(), kOpusPacketFrames);
    fixture.sample_rate = audio.sample_rate;
    fixture.channel_count = audio.channel_count;
    fixture.format = SampleFormat::kF32Planar;
    return fixture;
  }

  absl::StatusOr<PresentationFixture> LoadPresentationFixture() override {
    auto clip = ReadClip();
    if (!clip.ok()) {
      return clip.status();
    }
    if (output_path_ == kWebCodecsPath) {
      Shorten(clip->video_samples, kShortVideoSamples);
      Shorten(clip->audio_samples, kShortAudioSamples);
      return Present(*std::move(clip), 3, 15);
    }
    return Present(*std::move(clip), 12, 25);
  }

  absl::StatusOr<PresentationFixture> LoadTruncationFixture() override {
    if (output_path_ != kWebCodecsPath) {
      return LoadPresentationFixture();
    }
    auto clip = ReadClip();
    if (!clip.ok()) {
      return clip.status();
    }
    const auto& video = clip->video_samples;
    const auto second = std::find_if(
        std::next(video.begin()), video.end(),
        [](const EncodedSample& sample) { return sample.key_frame; });
    if (std::distance(second, video.end()) <
        static_cast<std::ptrdiff_t>(kSamplesPerTruncationGroup)) {
      return absl::InvalidArgumentError(
          "the conformance clip lacks a second video access point");
    }
    std::vector<EncodedSample> groups(
        video.begin(), video.begin() + kSamplesPerTruncationGroup);
    for (auto it = second; it != second + kSamplesPerTruncationGroup; ++it) {
      EncodedSample sample = *it;
      Delay(sample, kTruncationGapSeconds);
      groups.push_back(std::move(sample));
    }
    clip->video_samples = std::move(groups);
    Shorten(clip->audio_samples, kShortAudioSamples);
    return Present(*std::move(clip), kSamplesPerTruncationGroup, 15);
  }

  absl::StatusOr<std::string> ServeHttp(const HttpFixture& fixture) override {
    std::string body;
    for (const auto& chunk : fixture.chunks) {
      body.append(chunk);
    }
    return Register(fixture.status, body, fixture.unreachable, false);
  }

  absl::StatusOr<ByteStreamFixture> LoadByteStreamFixture() override {
    return ByteFixture("conformance byte stream", false);
  }

  absl::StatusOr<ByteStreamFixture> LoadByteStreamHttpRangeFixture() override {
    return ByteFixture("conformance byte stream with ranges", true);
  }

  absl::StatusOr<std::string> LoadByteStreamErrorFixture() override {
    return Register(404, "not found", false, false);
  }

 private:
  static absl::StatusOr<std::string> Register(int status, std::string_view body,
                                              bool unreachable, bool ranged) {
    const std::unique_ptr<char, decltype(&std::free)> url(
        RegisterHttpFixture(status, body.data(), body.size(), unreachable,
                            ranged),
        std::free);
    if (url == nullptr) {
      return absl::UnavailableError("could not register the HTTP fixture");
    }
    return std::string(url.get());
  }

  static absl::StatusOr<ByteStreamFixture> ByteFixture(std::string_view body,
                                                       bool ranged) {
    auto url = Register(200, body, false, ranged);
    if (!url.ok()) {
      return url.status();
    }
    return ByteStreamFixture{.url = *std::move(url),
                             .bytes = {body.begin(), body.end()},
                             .seekable = ranged};
  }

  [[nodiscard]] PresentationFixture Present(Clip clip, size_t video_preroll,
                                            size_t audio_preroll) const {
    PresentationFixture fixture;
    fixture.output_mode =
        output_path_ == kMsePath ? OutputMode::kPunchOut : OutputMode::kTexture;
    fixture.video.info = clip.video;
    fixture.audio.info = clip.audio;
    fixture.video_preroll_samples = video_preroll;
    fixture.audio_preroll_samples = audio_preroll;
    for (size_t i = 0; i < clip.video_samples.size(); ++i) {
      if (clip.video_samples[i].key_frame) {
        fixture.video_access_points.push_back(i);
      }
    }
    fixture.video_end = EndOf(clip.video_samples);
    fixture.audio_end = EndOf(clip.audio_samples);
    fixture.video_samples = std::move(clip.video_samples);
    fixture.audio_samples = std::move(clip.audio_samples);
    fixture.steppable_clock = false;
    return fixture;
  }

  static void Shorten(std::vector<EncodedSample>& samples, size_t count) {
    samples.resize(std::min(samples.size(), count));
  }

  std::unique_ptr<Port> port_;
  int output_path_ = 0;
};

std::unique_ptr<PortHarness> MakeHarness(
    const std::shared_ptr<ControlTaskRunner>& control, int output_path) {
  auto transport = web::FetchHttpTransport::Create();
  if (!transport.ok()) {
    ADD_FAILURE() << transport.status();
    return nullptr;
  }
  OfferOutputs(output_path);
  absl::Cleanup release_outputs = [] { ReleaseOutputs(); };
  web::WebPortOptions options;
  options.output = web::ClaimEmscriptenMediaOutput();
  options.frame_output = web::ClaimEmscriptenFrameOutput();
  options.transport = std::move(*transport);
  options.now = [] { return absl::Milliseconds(emscripten_get_now()); };
  options.log = [](LogLevel level, std::string_view message) {
    if (level >= LogLevel::kWarning) {
      std::cerr << "port log: " << message << '\n';
    }
  };
  if (options.output == nullptr || options.frame_output == nullptr) {
    ADD_FAILURE() << "the browser outputs are unavailable";
    return nullptr;
  }
  auto port = web::CreateWebPort(std::move(options));
  if (!port.ok()) {
    ADD_FAILURE() << port.status();
    return nullptr;
  }
  if (const absl::Status status =
          (*port)->SetControlTaskRunner(std::make_shared<HostRunner>(control));
      !status.ok()) {
    ADD_FAILURE() << status;
    return nullptr;
  }
  auto harness =
      std::make_unique<BrowserHarness>(std::move(*port), output_path);
  std::move(release_outputs).Cancel();
  return harness;
}

PortCase WebCase(std::string name, int output_path,
                 std::set<Capability> capabilities) {
  capabilities.insert(
      {Capability::kAsyncGrants, Capability::kHttpFixture,
       Capability::kCoarseHttpTiming, Capability::kPresentationFixture,
       Capability::kByteStreamFixture, Capability::kByteStreamHttpRangeFixture,
       Capability::kByteStreamErrorFixture});
  return PortCase{
      .name = std::move(name),
      .factory =
          [output_path](const std::shared_ptr<ControlTaskRunner>& control) {
            return MakeHarness(control, output_path);
          },
      .capabilities = std::move(capabilities),
      .capability_query_budget = absl::Milliseconds(1)};
}

const std::vector<PortCase>& Cases() {
  static const std::vector<PortCase> cases = {
      WebCase("MediaSource", kMsePath,
              {Capability::kPunchOutOutput, Capability::kWaitsForEveryStream}),
      WebCase(
          "WebCodecs", kWebCodecsPath,
          {Capability::kTextureOutput, Capability::kComponents,
           Capability::kDecoderVideoFixture, Capability::kDecoderAudioFixture,
           Capability::kEvidence, Capability::kErrorInjection})};
  return cases;
}

LUX_INSTANTIATE_PORT_CONFORMANCE(Web, Cases());

}
}

extern "C" EMSCRIPTEN_KEEPALIVE int RunPortConformance(const char* filter) {
  std::string program = "web_port_conformance";
  std::string report = "--conformance_report=/conformance.json";
  std::array arguments{program.data(), report.data()};
  testing::InitGoogleTest();
  GTEST_FLAG_SET(filter, filter);
  bool report_write_failed = false;
  penumbra::conformance::InstallReportFromArguments(
      static_cast<int>(arguments.size()), arguments.data(),
      report_write_failed);
  const int result = RUN_ALL_TESTS();
  return report_write_failed ? 1 : result;
}
