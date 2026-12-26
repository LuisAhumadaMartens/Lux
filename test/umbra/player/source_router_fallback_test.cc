#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "fake_http_transport.h"
#include "fake_stream_provider.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/base/url_redactor.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/pipeline/fallback_source.h"
#include "umbra/pipeline/open_rejection.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/source_router.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/source/buffered_reader.h"
#include "umbra/source/data_source.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace umbra::player::internal {
namespace {

struct SlotState {
  bool accepts = true;
  std::optional<absl::Status> open_failure;
  int probes = 0;
  int sources = 0;
  int opens = 0;
  std::string name_hint;
};

class SlotSource final : public pipeline::SampleSource {
 public:
  SlotSource(std::shared_ptr<SlotState> state,
             pipeline::OpenRejectionHandler on_rejected)
      : state_(std::move(state)), on_rejected_(std::move(on_rejected)) {}

  void Open(std::shared_ptr<pipeline::SampleSink> sink) override {
    ++state_->opens;
    if (!state_->open_failure.has_value()) {
      sink->OnOpened({});
      return;
    }
    const base::ErrorCatalogueEntry* entry =
        base::FindError(base::ErrorCode::kMediaCorrupt);
    const base::ErrorDetail detail{base::ErrorCode::kMediaCorrupt,
                                   entry->category,
                                   base::ErrorSeverity::kFatal,
                                   entry->retryable,
                                   {},
                                   nullptr};
    if (!on_rejected_ || !on_rejected_(*state_->open_failure, detail)) {
      sink->OnOpenFailed(detail);
    }
  }
  void RequestSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                      size_t max_samples) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    static_cast<void>(max_samples);
  }
  [[nodiscard]] pipeline::SeekPoint ResolveSeek(
      penumbra::MediaTime position, pipeline::SeekMode mode,
      pipeline::FastSeekSnap snap) const override {
    static_cast<void>(mode);
    static_cast<void>(snap);
    return {.presentation_time = position, .decode_time = position};
  }
  void Seek(penumbra::SeekTicket ticket,
            penumbra::MediaTime decode_position) override {
    static_cast<void>(ticket);
    static_cast<void>(decode_position);
  }
  void Close() override {}

 private:
  std::shared_ptr<SlotState> state_;
  pipeline::OpenRejectionHandler on_rejected_;
};

class Slot final : public pipeline::FallbackSlot {
 public:
  explicit Slot(std::shared_ptr<SlotState> state) : state_(std::move(state)) {}

  [[nodiscard]] bool Accepts(std::span<const uint8_t> window,
                             std::string_view name_hint) const override {
    static_cast<void>(window);
    ++state_->probes;
    state_->name_hint = name_hint;
    return state_->accepts;
  }

  [[nodiscard]] std::unique_ptr<pipeline::SampleSource> CreateSource(
      std::shared_ptr<source::DataSource> data_source,
      std::shared_ptr<source::BufferedReader> reader, std::string name_hint,
      pipeline::OpenRejectionHandler on_rejected) override {
    static_cast<void>(data_source);
    static_cast<void>(reader);
    static_cast<void>(name_hint);
    ++state_->sources;
    return std::make_unique<SlotSource>(state_, std::move(on_rejected));
  }

 private:
  std::shared_ptr<SlotState> state_;
};

class Sink final : public pipeline::SampleSink {
 public:
  void OnOpened(pipeline::SourceDescription value) override {
    static_cast<void>(value);
    ++opened;
  }
  void OnOpenFailed(base::ErrorDetail value) override {
    failure = std::move(value);
    ++failed;
  }
  void OnDurationChanged(penumbra::MediaTime duration) override {
    static_cast<void>(duration);
  }
  void OnSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    static_cast<void>(samples);
  }
  void OnEndOfStream(penumbra::SeekTicket ticket, uint32_t track_id) override {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
  }
  void OnSourceError(base::ErrorDetail value) override {
    failure = std::move(value);
    ++failed;
  }

  int opened = 0;
  int failed = 0;
  std::optional<base::ErrorDetail> failure;
};

std::vector<uint8_t> ReadFixture(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::vector<uint8_t> UnrecognisedFile() {
  std::vector<uint8_t> bytes(8192, 0);
  bytes[0] = 'O';
  bytes[1] = 'g';
  bytes[2] = 'g';
  bytes[3] = 'S';
  return bytes;
}

class SourceRouterFallbackTest : public ::testing::Test {
 protected:
  SourceRouterFallbackTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        redactor_(std::make_shared<const base::UrlRedactor>()),
        slot_(std::make_shared<SlotState>()) {}

  void TearDown() override {
    if (source_ != nullptr) {
      ASSERT_TRUE(runner_->PostTask([this] { source_->Close(); }));
      environment_.RunUntilIdle();
    }
  }

  void Open(std::vector<uint8_t> content, const std::string& url,
            settings::DemuxFfmpegMode mode) {
    ASSERT_FALSE(content.empty());
    provider_ = std::make_shared<source::test::FakeStreamProvider>(
        std::move(content), true, true, 4096);
    auto registry = std::make_shared<source::SchemeRegistry>();
    ASSERT_TRUE(registry->RegisterByteStream(provider_).ok());
    auto resolver =
        std::make_shared<source::SourceResolver>(registry, redactor_);
    auto create = CreateSourceResolver(
        resolver, runner_, std::make_shared<source::test::FakeHttpTransport>(),
        redactor_, {}, {}, {}, {}, std::make_shared<Slot>(slot_));
    settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
    ASSERT_TRUE(
        store
            .Set(settings::Layer::kIntegrator, settings::kDemuxFfmpegMode, mode)
            .ok());
    TextTrackRoutingOptions options;
    options.cue_memory_budget_bytes = size_t{1024} * 1024;
    source_ = create(url, nullptr, options, {}, false, {},
                     manifest::kDefaultDashMpdMaxBytes, store.TakeSnapshot());
    ASSERT_NE(source_, nullptr);
    ASSERT_TRUE(runner_->PostTask([this] { source_->Open(sink_); }));
    for (size_t step = 0; step < 200; ++step) {
      environment_.RunUntilIdle();
      if (sink_->opened + sink_->failed > 0) {
        break;
      }
      provider_->StepAll();
    }
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<SlotState> slot_;
  std::shared_ptr<source::test::FakeStreamProvider> provider_;
  std::unique_ptr<pipeline::SampleSource> source_;
  std::shared_ptr<Sink> sink_ = std::make_shared<Sink>();
};

std::vector<uint8_t> OwnParserFile() {
  return ReadFixture(std::string(LUX_PROGRESSIVE_FIXTURE_DIR) +
                     "/progressive_faststart.mp4");
}

std::vector<uint8_t> OwnParserRejects() {
  return ReadFixture(std::string(LUX_FALLBACK_FIXTURE_DIR) +
                     "/mpeg4_part2.mp4");
}

TEST_F(SourceRouterFallbackTest, AFileWithNoOwnParserGoesToTheSlot) {
  Open(UnrecognisedFile(), "fake://example.test/a.ogg",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->sources, 1);
  EXPECT_EQ(slot_->name_hint, "source.ogg");
  EXPECT_EQ(sink_->opened, 1);
  EXPECT_EQ(sink_->failed, 0);
}

TEST_F(SourceRouterFallbackTest, AFileTheSlotDoesNotKnowKeepsItsError) {
  slot_->accepts = false;
  Open(UnrecognisedFile(), "fake://example.test/a.ogg",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->probes, 1);
  EXPECT_EQ(slot_->sources, 0);
  EXPECT_EQ(sink_->failed, 1);
}

TEST_F(SourceRouterFallbackTest, OffNeverAsksTheSlot) {
  Open(UnrecognisedFile(), "fake://example.test/a.ogg",
       settings::DemuxFfmpegMode::kOff);
  EXPECT_EQ(slot_->probes, 0);
  EXPECT_EQ(sink_->failed, 1);
}

TEST_F(SourceRouterFallbackTest, FallbackModeKeepsTheOwnParser) {
  Open(OwnParserFile(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->probes, 0);
  EXPECT_EQ(sink_->opened, 1);
}

TEST_F(SourceRouterFallbackTest, PreferSendsARecognisedFileToTheSlot) {
  Open(OwnParserFile(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kPrefer);
  EXPECT_EQ(slot_->sources, 1);
  EXPECT_EQ(sink_->opened, 1);
}

TEST_F(SourceRouterFallbackTest, PreferUsesTheOwnParserWhenTheProbeRefuses) {
  slot_->accepts = false;
  Open(OwnParserFile(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kPrefer);
  EXPECT_EQ(slot_->sources, 0);
  EXPECT_EQ(sink_->opened, 1);
}

TEST_F(SourceRouterFallbackTest, PreferUsesTheOwnParserWhenTheSlotRejects) {
  slot_->open_failure = absl::InvalidArgumentError("not a container");
  Open(OwnParserFile(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kPrefer);
  EXPECT_EQ(slot_->sources, 1);
  EXPECT_EQ(sink_->opened, 1);
  EXPECT_EQ(sink_->failed, 0);
}

TEST_F(SourceRouterFallbackTest, AFileTheOwnParserRejectsIsRetriedOnce) {
  Open(OwnParserRejects(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->sources, 1);
  EXPECT_EQ(sink_->opened, 1);
  EXPECT_EQ(sink_->failed, 0);
}

TEST_F(SourceRouterFallbackTest, ASecondRejectionIsReported) {
  slot_->open_failure = absl::InvalidArgumentError("not a container");
  Open(OwnParserRejects(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->sources, 1);
  EXPECT_EQ(sink_->opened, 0);
  EXPECT_EQ(sink_->failed, 1);
}

TEST_F(SourceRouterFallbackTest, AFailedRetryProbeReportsTheOwnRejection) {
  slot_->accepts = false;
  Open(OwnParserRejects(), "fake://example.test/a.mp4",
       settings::DemuxFfmpegMode::kFallback);
  EXPECT_EQ(slot_->sources, 0);
  EXPECT_EQ(sink_->opened, 0);
  EXPECT_EQ(sink_->failed, 1);
}

}
}
