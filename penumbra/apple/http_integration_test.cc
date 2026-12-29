#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "fetch_test_support.h"
#include "gtest/gtest.h"
#include "http_fixture_server.h"
#include "mp4_builder.h"
#include "penumbra/apple/apple_port.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_provider.h"
#include "recovery_test_support.h"
#include "test_support.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/single_thread_task_executor.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/base/url_redactor.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/mp4_demuxer.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/fetch/recovery_ladder.h"
#include "umbra/fetch/segment_fetcher.h"
#include "umbra/source/byte_stream_data_source.h"
#include "umbra/source/data_source.h"
#include "umbra/source/idle_read_guard.h"
#include "umbra/source/read_request.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace penumbra::apple {
namespace {

namespace base = umbra::base;
namespace demux = umbra::demux;
namespace fetch = umbra::fetch;
namespace source = umbra::source;

using test::FixtureConnection;
using test::FixtureRequest;
using test::FixtureResponse;
using test::HttpFixtureServer;

using Content = std::shared_ptr<const std::string>;
using Flag = std::shared_ptr<std::atomic<bool>>;

constexpr std::chrono::seconds kWaitLimit{30};
constexpr int kDefaultRedirectLimit = 20;
constexpr uint32_t kSampleBytes = 4000;
constexpr uint32_t kSampleDurationMs = 40;
constexpr size_t kMovieSamples = 400;
constexpr size_t kBurstSamples = 40;
constexpr size_t kPlayedBeforeSeek = 10;
constexpr size_t kSeekSample = 350;
constexpr size_t kPlayedAfterSeek = 20;

Content Pattern(size_t size) {
  std::string bytes(size, '\0');
  for (size_t index = 0; index < size; ++index) {
    bytes[index] =
        static_cast<char>('a' + (((index * 7) + (index / 251)) % 26));
  }
  return std::make_shared<const std::string>(std::move(bytes));
}

Flag MakeFlag() { return std::make_shared<std::atomic<bool>>(false); }

class Gate {
 public:
  void Open() {
    {
      const std::scoped_lock lock(mutex_);
      open_ = true;
    }
    condition_.notify_all();
  }

  void Wait() {
    std::unique_lock lock(mutex_);
    condition_.wait_for(lock, kWaitLimit, [this] { return open_; });
  }

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  bool open_ = false;
};

struct RequestedRange {
  uint64_t first = 0;
  std::optional<uint64_t> last;
};

std::optional<RequestedRange> RangeOf(const FixtureRequest& request) {
  std::string_view value = request.Header("range");
  if (!absl::ConsumePrefix(&value, "bytes=")) {
    return std::nullopt;
  }
  const size_t dash = value.find('-');
  RequestedRange range;
  if (dash == std::string_view::npos ||
      !absl::SimpleAtoi(value.substr(0, dash), &range.first)) {
    return std::nullopt;
  }
  if (uint64_t last = 0; absl::SimpleAtoi(value.substr(dash + 1), &last)) {
    range.last = last;
  }
  return range;
}

std::vector<std::string> RangesOf(const HttpFixtureServer& server) {
  std::vector<std::string> ranges;
  for (const FixtureRequest& request : server.Requests()) {
    ranges.emplace_back(request.Header("range"));
  }
  return ranges;
}

size_t CountTarget(const HttpFixtureServer& server, std::string_view target) {
  const std::vector<FixtureRequest> requests = server.Requests();
  return static_cast<size_t>(
      std::ranges::count_if(requests, [target](const FixtureRequest& request) {
        return request.target == target;
      }));
}

std::vector<int64_t> GapsMs(const HttpFixtureServer& server,
                            std::string_view target) {
  std::vector<int64_t> gaps;
  std::optional<std::chrono::steady_clock::time_point> previous;
  for (const FixtureRequest& request : server.Requests()) {
    if (request.target != target) {
      continue;
    }
    if (previous.has_value()) {
      gaps.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(
                         request.received - previous.value_or(request.received))
                         .count());
    }
    previous = request.received;
  }
  return gaps;
}

bool EachAtLeast(const std::vector<int64_t>& values,
                 const std::vector<int64_t>& floors) {
  return values.size() == floors.size() &&
         std::ranges::equal(values, floors, std::ranges::greater_equal());
}

std::string Describe(const source::DataSourceInfo& info) {
  return absl::StrCat(info.seekable ? "seekable " : "sequential ",
                      info.size.value_or(0), " ", info.content_type, " ",
                      info.final_url);
}

std::vector<HttpHeader> MovieHeaders(bool ranges) {
  std::vector<HttpHeader> headers = {
      {.name = "Content-Type", .value = "video/mp4"}};
  if (ranges) {
    headers.push_back({.name = "Accept-Ranges", .value = "bytes"});
  }
  return headers;
}

std::string Partial(const std::string& content, uint64_t first, uint64_t last) {
  return FixtureResponse(
      206,
      {{.name = "Content-Type", .value = "video/mp4"},
       {.name = "Content-Range",
        .value =
            absl::StrCat("bytes ", first, "-", last, "/", content.size())}},
      std::string_view(content).substr(static_cast<size_t>(first),
                                       static_cast<size_t>(last - first + 1)));
}

HttpFixtureServer::Handler FileHandler(Content content, bool ranges) {
  return [content = std::move(content), ranges](FixtureConnection& connection,
                                                const FixtureRequest& request) {
    const std::optional<RequestedRange> range =
        ranges ? RangeOf(request) : std::nullopt;
    const size_t size = content->size();
    if (!range.has_value()) {
      connection.Send(FixtureResponse(200, MovieHeaders(ranges), *content));
      return;
    }
    const RequestedRange wanted = range.value_or(RequestedRange());
    if (wanted.first >= size) {
      connection.Send(FixtureResponse(
          416,
          {{.name = "Content-Range", .value = absl::StrCat("bytes */", size)}},
          ""));
      return;
    }
    connection.Send(
        Partial(*content, wanted.first,
                std::min<uint64_t>(wanted.last.value_or(size - 1), size - 1)));
  };
}

HttpFixtureServer::Handler RedirectChain(Content body) {
  return [body = std::move(body)](FixtureConnection& connection,
                                  const FixtureRequest& request) {
    std::string_view hop = request.target;
    int remaining = 0;
    if (absl::ConsumePrefix(&hop, "/hop/") &&
        absl::SimpleAtoi(hop, &remaining) && remaining > 0) {
      connection.Send(FixtureResponse(
          302,
          {{.name = "Location", .value = absl::StrCat("/hop/", remaining - 1)}},
          ""));
      return;
    }
    connection.Send(FixtureResponse(200, MovieHeaders(false), *body));
  };
}

HttpFixtureServer::Handler SilentHandler(Flag closed) {
  return [closed = std::move(closed)](FixtureConnection& connection,
                                      const FixtureRequest& request) {
    static_cast<void>(request);
    closed->store(connection.WaitUntilClosed(kWaitLimit));
  };
}

HttpFixtureServer::Handler StalledBodyHandler(Content content, size_t sent,
                                              Flag closed) {
  return [content = std::move(content), sent, closed = std::move(closed)](
             FixtureConnection& connection, const FixtureRequest& request) {
    static_cast<void>(request);
    connection.Send(
        test::FixtureHead(200, MovieHeaders(false), content->size()));
    connection.Send(std::string_view(*content).substr(0, sent));
    closed->store(connection.WaitUntilClosed(kWaitLimit));
  };
}

HttpFixtureServer::Handler BusyHandler(int refusals,
                                       std::vector<HttpHeader> refusal_headers,
                                       Content segment) {
  const auto remaining = std::make_shared<std::atomic<int>>(refusals);
  return [remaining, refusal_headers = std::move(refusal_headers),
          segment = std::move(segment)](FixtureConnection& connection,
                                        const FixtureRequest& request) {
    if (request.target == "/v1/seg0.m4s" && remaining->fetch_sub(1) > 0) {
      connection.Send(FixtureResponse(503, refusal_headers, "busy"));
      return;
    }
    connection.Send(FixtureResponse(200, MovieHeaders(false), *segment));
  };
}

struct Movie {
  demux::test::BuiltFile file;
  Content bytes;
  size_t burst = 0;
};

Movie BuildMovie() {
  demux::test::TrackSpec video;
  video.id = 1;
  video.timescale = 1000;
  video.codec = demux::test::TestCodec::kAvc;
  for (size_t index = 0; index < kMovieSamples; ++index) {
    video.samples.push_back(
        demux::test::MakeSample(kSampleBytes + static_cast<uint32_t>(index),
                                kSampleDurationMs, 0, true));
  }
  demux::test::ProgressiveSpec spec;
  spec.tracks = {video};
  Movie movie;
  movie.file = demux::test::BuildProgressive(spec);
  const demux::test::Bytes flat = movie.file.Flatten();
  movie.bytes = std::make_shared<const std::string>(
      reinterpret_cast<const char*>(flat.data()), flat.size());
  movie.burst = static_cast<size_t>(movie.file.expected[kBurstSamples].offset);
  return movie;
}

struct Superseded {
  std::shared_ptr<Gate> resumed = std::make_shared<Gate>();
  Flag closed = MakeFlag();
  Flag finished = MakeFlag();
};

HttpFixtureServer::Handler StalledMovieHandler(Content movie, size_t burst,
                                               Superseded first) {
  return [movie = std::move(movie), burst, first = std::move(first)](
             FixtureConnection& connection, const FixtureRequest& request) {
    const std::optional<RequestedRange> range = RangeOf(request);
    if (range.has_value()) {
      first.resumed->Open();
      connection.Send(Partial(*movie, range.value_or(RequestedRange()).first,
                              movie->size() - 1));
      return;
    }
    connection.Send(test::FixtureHead(200, MovieHeaders(true), movie->size()));
    connection.Send(std::string_view(*movie).substr(0, burst));
    first.resumed->Wait();
    connection.Send(std::string_view(*movie).substr(burst));
    first.closed->store(connection.WaitUntilClosed(kWaitLimit));
    first.finished->store(true);
  };
}

std::vector<size_t> SampleIndices(const demux::test::RecordingOutput& output,
                                  const demux::test::BuiltFile& file) {
  std::vector<size_t> indices;
  for (const EncodedSample& sample : output.samples) {
    const std::span<const uint8_t> data = sample.data.span();
    const size_t index = data.size() - kSampleBytes;
    const bool known = data.size() >= kSampleBytes &&
                       index < file.expected.size() &&
                       std::ranges::equal(data, file.expected[index].data);
    indices.push_back(known ? index : file.expected.size());
  }
  return indices;
}

absl::StatusOr<uint64_t> SeekToSample(
    demux::Demuxer& demuxer, const demux::test::RecordingOutput& output,
    size_t sample) {
  if (output.seek_map == nullptr) {
    return absl::FailedPreconditionError("the movie has no seek map");
  }
  const std::optional<demux::SeekPoint> point =
      output.seek_map->SeekPointFor(MediaTime::FromMilliseconds(
          static_cast<int64_t>(sample) * kSampleDurationMs));
  if (!point.has_value()) {
    return absl::NotFoundError("the seek map has no point for the sample");
  }
  return demuxer.Seek(point.value_or(demux::SeekPoint()));
}

std::vector<size_t> IndicesAcrossSeek(size_t played) {
  std::vector<size_t> indices;
  indices.reserve(played + kPlayedAfterSeek);
  for (size_t index = 0; index < played; ++index) {
    indices.push_back(index);
  }
  for (size_t index = 0; index < kPlayedAfterSeek; ++index) {
    indices.push_back(kSeekSample + index);
  }
  return indices;
}

struct Outcome {
  std::optional<HttpResponseHead> head;
  std::string body;
  std::vector<absl::Duration> arrivals;
  std::optional<HttpMetrics> metrics;
  std::optional<absl::Status> error;
};

class Collector final : public HttpTransportCallbacks {
 public:
  absl::Status OnResponse(HttpResponseHead head) override {
    const std::scoped_lock lock(mutex_);
    outcome_.head = std::move(head);
    return absl::OkStatus();
  }

  absl::Status OnChunk(HttpChunk chunk) override {
    const std::scoped_lock lock(mutex_);
    const std::span<const uint8_t> view = chunk.data.span();
    outcome_.body.append(reinterpret_cast<const char*>(view.data()),
                         view.size());
    outcome_.arrivals.push_back(chunk.arrival_time);
    return absl::OkStatus();
  }

  absl::Status OnComplete(HttpMetrics metrics) override {
    const std::scoped_lock lock(mutex_);
    outcome_.metrics = std::move(metrics);
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status error) override {
    const std::scoped_lock lock(mutex_);
    outcome_.error = std::move(error);
    return absl::OkStatus();
  }

  [[nodiscard]] bool Finished() {
    const std::scoped_lock lock(mutex_);
    return outcome_.metrics.has_value() || outcome_.error.has_value();
  }

  [[nodiscard]] Outcome Snapshot() {
    const std::scoped_lock lock(mutex_);
    return outcome_;
  }

 private:
  std::mutex mutex_;
  Outcome outcome_;
};

struct Failure {
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  bool retryable = true;
  std::string status;
  std::string message;
};

Failure FailureOf(const absl::Status& status) {
  Failure failure;
  failure.message = std::string(status.message());
  const absl::StatusOr<std::optional<base::ErrorDetail>> detail =
      base::GetErrorDetail(status);
  if (!detail.ok() || !detail->has_value()) {
    ADD_FAILURE() << "no error detail on " << status;
    return failure;
  }
  const base::ErrorDetail found = detail->value_or(base::ErrorDetail());
  failure.code = found.code;
  failure.retryable = found.retryable;
  if (const auto entry = found.context.find("status");
      entry != found.context.end()) {
    failure.status = entry->second;
  }
  return failure;
}

void ExpectWholeResponse(const Outcome& outcome, const HttpMetrics& metrics,
                         const std::string& content, const std::string& url) {
  EXPECT_EQ(outcome.body, content);
  EXPECT_EQ(metrics.status, 200);
  EXPECT_EQ(metrics.body_bytes, content.size());
  EXPECT_EQ(metrics.protocol, HttpProtocol::kHttp1_1);
  EXPECT_EQ(metrics.final_url, url);
  EXPECT_FALSE(metrics.coarse_timing);
}

void ExpectOrderedTimes(const HttpMetrics& metrics) {
  EXPECT_GT(metrics.request_start, absl::ZeroDuration());
  EXPECT_LE(metrics.request_start, metrics.response_start);
  EXPECT_LE(metrics.response_start, metrics.completion);
  EXPECT_TRUE(metrics.connect.has_value());
  const absl::Duration connect =
      metrics.connect.value_or(absl::InfiniteDuration());
  EXPECT_GE(connect, absl::ZeroDuration());
  EXPECT_LE(connect, metrics.completion - metrics.request_start);
}

void ExpectArrivalsWithin(const std::vector<absl::Duration>& arrivals,
                          const HttpMetrics& metrics) {
  ASSERT_FALSE(arrivals.empty());
  EXPECT_TRUE(std::ranges::is_sorted(arrivals));
  EXPECT_GE(arrivals.front(), metrics.response_start);
  EXPECT_LE(arrivals.back(), metrics.completion);
}

void ExpectTransferSample(const fetch::TransferSample& sample, size_t bytes) {
  EXPECT_EQ(sample.kind, fetch::StreamKind::kVideo);
  EXPECT_EQ(sample.request_class, RequestClass::kMedia);
  EXPECT_EQ(sample.bytes, bytes);
  EXPECT_GE(sample.time_to_first_byte, absl::ZeroDuration());
  EXPECT_GE(sample.transfer_time, absl::ZeroDuration());
  EXPECT_FALSE(sample.coarse_timing);
}

struct FetchStack {
  std::shared_ptr<fetch::test::ErrorSink> sink =
      std::make_shared<fetch::test::ErrorSink>();
  std::shared_ptr<fetch::test::FixedPolicy> policy =
      std::make_shared<fetch::test::FixedPolicy>();
  std::shared_ptr<fetch::test::RecordingTiming> timing =
      std::make_shared<fetch::test::RecordingTiming>();
  std::shared_ptr<fetch::test::RecordingObserver> observer =
      std::make_shared<fetch::test::RecordingObserver>();
  std::shared_ptr<fetch::RecoveryLadder> ladder;
  std::unique_ptr<fetch::SegmentFetcher> fetcher;
  std::unique_ptr<fetch::FetcherRecoveryTarget> target;
};

class AppleHttpIntegrationTest : public ::testing::Test {
 protected:
  void SetUp() override { BuildPipeline({}); }

  void BuildPipeline(ApplePortOptions options) {
    absl::StatusOr<std::unique_ptr<Port>> port =
        CreateApplePort(std::move(options));
    ASSERT_TRUE(port.ok()) << port.status();
    port_ = *std::move(port);
    auto guard = source::IdleReadGuard::Create(runner_);
    ASSERT_TRUE(guard.ok()) << guard.status();
    idle_read_ = *std::move(guard);
    auto registry = std::make_shared<source::SchemeRegistry>();
    const std::vector<std::shared_ptr<ByteStreamProvider>> providers =
        port_->ByteStreamProviders();
    for (const std::shared_ptr<ByteStreamProvider>& provider : providers) {
      ASSERT_TRUE(
          registry->RegisterByteStream(idle_read_->Wrap(provider)).ok());
    }
    resolver_ = std::make_unique<source::SourceResolver>(registry, redactor_);
    absl::StatusOr<std::shared_ptr<HttpTransport>> transport =
        port_->GetHttpTransport();
    ASSERT_TRUE(transport.ok()) << transport.status();
    transport_ = *std::move(transport);
  }

  void TearDown() override {
    for (const std::shared_ptr<Gate>& gate : gates_) {
      gate->Open();
    }
    Run([this] {
      if (fetch_.ladder != nullptr) {
        fetch_.ladder->SetTarget(nullptr);
      }
      fetch_.fetcher.reset();
      fetch_.target.reset();
      fetch_.ladder.reset();
      requests_.clear();
      sources_.clear();
    });
    for (const std::unique_ptr<HttpFixtureServer>& server : servers_) {
      server->Stop();
    }
  }

  void Run(std::function<void()> task) {
    ASSERT_TRUE(runner_->PostTask(std::move(task)));
    executor_.RunUntilIdle();
  }

  bool RunUntil(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + kWaitLimit;
    while (std::chrono::steady_clock::now() < deadline) {
      executor_.RunUntilIdle();
      if (done()) {
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
  }

  bool Settles(const Flag& flag) {
    return RunUntil([&flag] { return flag->load(); });
  }

  const HttpFixtureServer* Serve(
      HttpFixtureServer::Handler handler,
      std::optional<test::FixtureTls> tls = std::nullopt) {
    absl::StatusOr<std::unique_ptr<HttpFixtureServer>> server =
        HttpFixtureServer::Start(std::move(handler), std::move(tls));
    if (!server.ok()) {
      ADD_FAILURE() << server.status();
      return nullptr;
    }
    servers_.push_back(*std::move(server));
    return servers_.back().get();
  }

  void ShortenTimeouts() {
    ASSERT_TRUE(idle_read_
                    ->SetTimeouts({.connect = absl::Milliseconds(200),
                                   .read = absl::Milliseconds(300)})
                    .ok());
  }

  absl::StatusOr<std::shared_ptr<source::DataSource>> OpenSource(
      const std::string& url, uint64_t offset) {
    std::optional<absl::StatusOr<std::shared_ptr<source::DataSource>>> result;
    std::shared_ptr<source::OpenRequest> request;
    EXPECT_TRUE(runner_->PostTask([&] {
      absl::StatusOr<source::ResolvedSource> resolved = resolver_->Resolve(url);
      if (!resolved.ok()) {
        result = resolved.status();
        return;
      }
      ByteStreamRequest stream;
      stream.url = resolved->url.ToString();
      stream.offset = offset;
      request = source::ByteStreamDataSource::Open(
          resolved->byte_stream, std::move(stream), runner_, redactor_, {},
          [&](absl::StatusOr<std::shared_ptr<source::DataSource>> opened) {
            result = std::move(opened);
          });
    }));
    if (!RunUntil([&] { return result.has_value(); })) {
      Run([&] {
        if (request != nullptr) {
          request->Cancel();
        }
      });
    }
    return result.value_or(absl::InternalError("the open did not finish"));
  }

  std::shared_ptr<source::DataSource> Open(const std::string& url,
                                           uint64_t offset = 0) {
    absl::StatusOr<std::shared_ptr<source::DataSource>> opened =
        OpenSource(url, offset);
    if (!opened.ok()) {
      ADD_FAILURE() << opened.status();
      return nullptr;
    }
    sources_.push_back(*opened);
    return *opened;
  }

  Failure OpenFailure(const std::string& url) {
    const absl::StatusOr<std::shared_ptr<source::DataSource>> opened =
        OpenSource(url, 0);
    if (opened.ok()) {
      sources_.push_back(*opened);
      ADD_FAILURE() << "the source opened: " << url;
      return {};
    }
    return FailureOf(opened.status());
  }

  absl::StatusOr<std::string> ReadAt(source::DataSource& data, uint64_t offset,
                                     size_t size) {
    std::optional<absl::StatusOr<SharedBytes>> result;
    std::shared_ptr<source::ReadRequest> request;
    EXPECT_TRUE(runner_->PostTask([&] {
      request = data.Read(offset, size, [&](absl::StatusOr<SharedBytes> read) {
        result = std::move(read);
      });
    }));
    if (!RunUntil([&] { return result.has_value(); })) {
      Run([&] { request->Cancel(); });
    }
    const absl::StatusOr<SharedBytes> bytes =
        result.value_or(absl::InternalError("the read did not finish"));
    if (!bytes.ok()) {
      return bytes.status();
    }
    const std::span<const uint8_t> view = bytes->span();
    return std::string(reinterpret_cast<const char*>(view.data()), view.size());
  }

  std::string Read(source::DataSource& data, uint64_t offset, size_t size) {
    absl::StatusOr<std::string> bytes = ReadAt(data, offset, size);
    if (!bytes.ok()) {
      ADD_FAILURE() << bytes.status();
      return {};
    }
    return *std::move(bytes);
  }

  Failure ReadFailure(source::DataSource& data, uint64_t offset, size_t size) {
    const absl::StatusOr<std::string> bytes = ReadAt(data, offset, size);
    if (bytes.ok()) {
      ADD_FAILURE() << "the read returned " << bytes->size() << " bytes";
      return {};
    }
    return FailureOf(bytes.status());
  }

  absl::Status Feed(demux::Demuxer& demuxer, source::DataSource& data,
                    const demux::test::RecordingOutput& output,
                    size_t samples) {
    constexpr size_t kReadBytes = 4096;
    constexpr size_t kMaximumSteps = 100000;
    for (size_t steps = 0; steps < kMaximumSteps; ++steps) {
      if (output.samples.size() >= samples) {
        return absl::OkStatus();
      }
      const absl::StatusOr<demux::StepResult> step = demuxer.Step();
      if (!step.ok()) {
        return step.status();
      }
      if (step->kind == demux::StepKind::kEndOfStream) {
        return absl::OutOfRangeError("the movie ended first");
      }
      if (step->kind != demux::StepKind::kNeedMoreData) {
        continue;
      }
      const absl::Status appended = Append(demuxer, data, kReadBytes);
      if (!appended.ok()) {
        return appended;
      }
    }
    return absl::InternalError("the demuxer did not make progress");
  }

  absl::Status Append(demux::Demuxer& demuxer, source::DataSource& data,
                      size_t size) {
    const uint64_t offset = demuxer.NextOffset();
    const absl::StatusOr<std::string> bytes = ReadAt(data, offset, size);
    if (!bytes.ok()) {
      return bytes.status();
    }
    if (bytes->empty()) {
      demuxer.EndOfInput();
      return absl::OkStatus();
    }
    return demuxer.Append(
        offset,
        SharedBytes::Copy(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size())));
  }

  Outcome Request(HttpRequest request) {
    const auto collector = std::make_shared<Collector>();
    absl::StatusOr<std::unique_ptr<HttpRequestHandle>> started =
        transport_->Start(std::move(request), collector);
    if (!started.ok()) {
      ADD_FAILURE() << started.status();
      return {};
    }
    requests_.push_back(*std::move(started));
    EXPECT_TRUE(RunUntil([&collector] { return collector->Finished(); }));
    return collector->Snapshot();
  }

  Outcome Get(const std::string& url) {
    HttpRequest request;
    request.url = url;
    return Request(std::move(request));
  }

  void CreateFetch() {
    Run([this] {
      fetch_.policy->Set(fetch::test::Seconds(40), fetch::test::Seconds(40));
      fetch::RecoveryDependencies recovery;
      recovery.downstream = fetch_.sink;
      recovery.runner = runner_;
      recovery.clock = &base::GetDefaultTickClock();
      recovery.redactor = redactor_;
      recovery.jitter = std::make_shared<fetch::test::FixedJitter>(1.0);
      recovery.redundancy = std::make_shared<fetch::test::FakeRedundancy>();
      recovery.renditions = std::make_shared<fetch::test::FakeRenditions>();
      recovery.observer = fetch_.observer;
      recovery.live = std::make_shared<fetch::test::FakeProbe>();
      auto ladder = fetch::RecoveryLadder::Create(std::move(recovery),
                                                  fetch::RecoveryConfig{});
      ASSERT_TRUE(ladder.ok()) << ladder.status();
      fetch_.ladder = *std::move(ladder);
      fetch::FetcherDependencies dependencies;
      dependencies.transport = idle_read_->Wrap(transport_);
      dependencies.runner = runner_;
      dependencies.sink = fetch_.ladder;
      dependencies.policy = fetch_.policy;
      dependencies.timing = fetch_.timing;
      dependencies.clock = &base::GetDefaultTickClock();
      auto fetcher = fetch::SegmentFetcher::Create(std::move(dependencies),
                                                   fetch::FetchConfig{});
      ASSERT_TRUE(fetcher.ok()) << fetcher.status();
      fetch_.fetcher = *std::move(fetcher);
      fetch_.target =
          std::make_unique<fetch::FetcherRecoveryTarget>(fetch_.fetcher.get());
      fetch_.ladder->SetTarget(fetch_.target.get());
    });
  }

  bool FetchSegments(const HttpFixtureServer& server, size_t count) {
    CreateFetch();
    Run([this, base = server.BaseUrl() + "/v1", count] {
      fetch::StreamSelection selection;
      selection.track = fetch::test::MakeTrack(
          "video", fetch::StreamKind::kVideo,
          fetch::test::MakeIndex(
              fetch::test::IndexOptions().Base(base).Count(count).NoInit()));
      selection.base_url = absl::StrCat(base, "/manifest.mpd");
      ASSERT_TRUE(fetch_.ladder
                      ->SelectTrack(fetch::StreamKind::kVideo, selection,
                                    fetch::SwitchMode::kAfterInFlight)
                      .ok());
    });
    return RunUntil([this, count] {
      return fetch_.sink->sequences.size() >= count ||
             !fetch_.sink->errors.empty();
    });
  }

  base::SingleThreadTaskExecutor executor_;
  std::shared_ptr<base::SequencedTaskRunner> runner_ =
      executor_.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::shared_ptr<base::UrlRedactor> redactor_ =
      std::make_shared<base::UrlRedactor>();
  std::vector<std::shared_ptr<Gate>> gates_;
  std::vector<std::unique_ptr<HttpFixtureServer>> servers_;
  std::shared_ptr<Port> port_;
  std::shared_ptr<source::IdleReadGuard> idle_read_;
  std::unique_ptr<source::SourceResolver> resolver_;
  std::shared_ptr<HttpTransport> transport_;
  std::vector<std::shared_ptr<source::DataSource>> sources_;
  std::vector<std::unique_ptr<HttpRequestHandle>> requests_;
  FetchStack fetch_;
};

TEST_F(AppleHttpIntegrationTest, APartialResponseServesTheRequestedRange) {
  const Content content = Pattern(300000);
  const HttpFixtureServer* const server = Serve(FileHandler(content, true));
  ASSERT_NE(server, nullptr);
  const std::string url = server->BaseUrl() + "/movie.mp4";
  const uint64_t offset = 123457;
  const std::shared_ptr<source::DataSource> opened = Open(url, offset);
  ASSERT_NE(opened, nullptr);
  EXPECT_EQ(Describe(opened->Info()),
            absl::StrCat("seekable ", content->size(), " video/mp4 ", url));
  EXPECT_EQ(Read(*opened, offset, 70000), content->substr(offset, 70000));
  EXPECT_EQ(RangesOf(*server),
            std::vector<std::string>{absl::StrCat("bytes=", offset, "-")});
  EXPECT_EQ(server->Requests().front().Header("accept-encoding"), "identity");
}

TEST_F(AppleHttpIntegrationTest, AServerThatIgnoresRangesIsSkippedToTheOffset) {
  const Content content = Pattern(600000);
  const HttpFixtureServer* const server = Serve(FileHandler(content, false));
  ASSERT_NE(server, nullptr);
  const std::string url = server->BaseUrl() + "/movie.mp4";
  const std::shared_ptr<source::DataSource> whole = Open(url);
  ASSERT_NE(whole, nullptr);
  EXPECT_EQ(Read(*whole, 0, 1000), content->substr(0, 1000));
  const uint64_t offset = 400000;
  const std::shared_ptr<source::DataSource> ranged = Open(url, offset);
  ASSERT_NE(ranged, nullptr);
  EXPECT_EQ(Read(*ranged, offset, 5000), content->substr(offset, 5000));
  EXPECT_EQ(RangesOf(*server), (std::vector<std::string>{
                                   "", absl::StrCat("bytes=", offset, "-")}));
}

TEST_F(AppleHttpIntegrationTest, AnOffsetAtTheEndIsAnEmptyStreamFrom416) {
  const Content content = Pattern(1234);
  const HttpFixtureServer* const server = Serve(FileHandler(content, true));
  ASSERT_NE(server, nullptr);
  const std::shared_ptr<source::DataSource> opened =
      Open(server->BaseUrl() + "/movie.mp4", content->size());
  ASSERT_NE(opened, nullptr);
  EXPECT_EQ(opened->Info().size, content->size());
  EXPECT_TRUE(Read(*opened, content->size(), 10).empty());
  EXPECT_EQ(RangesOf(*server), std::vector<std::string>{absl::StrCat(
                                   "bytes=", content->size(), "-")});
}

TEST_F(AppleHttpIntegrationTest, ARedirectChainAtTheLimitIsFollowed) {
  const Content content = Pattern(2000);
  const HttpFixtureServer* const server = Serve(RedirectChain(content));
  ASSERT_NE(server, nullptr);
  const std::shared_ptr<source::DataSource> opened =
      Open(absl::StrCat(server->BaseUrl(), "/hop/", kDefaultRedirectLimit));
  ASSERT_NE(opened, nullptr);
  EXPECT_EQ(opened->Info().final_url, server->BaseUrl() + "/hop/0");
  EXPECT_EQ(Read(*opened, 0, content->size()), *content);
  EXPECT_EQ(server->Requests().size(),
            static_cast<size_t>(kDefaultRedirectLimit) + 1);
}

TEST_F(AppleHttpIntegrationTest, ARedirectChainOverTheLimitIsRefused) {
  const HttpFixtureServer* const server = Serve(RedirectChain(Pattern(2000)));
  ASSERT_NE(server, nullptr);
  const Failure failure = OpenFailure(
      absl::StrCat(server->BaseUrl(), "/hop/", kDefaultRedirectLimit + 1));
  EXPECT_FALSE(failure.retryable);
  EXPECT_TRUE(absl::StrContains(failure.message, "too many redirects"))
      << failure.message;
  EXPECT_EQ(server->Requests().size(),
            static_cast<size_t>(kDefaultRedirectLimit) + 1);
  EXPECT_EQ(CountTarget(*server, "/hop/0"), 0U);
}

TEST_F(AppleHttpIntegrationTest, AConfiguredRedirectLimitIsEnforced) {
  ApplePortOptions options;
  options.http.max_redirects = 2;
  BuildPipeline(std::move(options));
  const HttpFixtureServer* const server = Serve(RedirectChain(Pattern(2000)));
  ASSERT_NE(server, nullptr);
  const std::shared_ptr<source::DataSource> followed =
      Open(server->BaseUrl() + "/hop/2");
  ASSERT_NE(followed, nullptr);
  EXPECT_EQ(followed->Info().final_url, server->BaseUrl() + "/hop/0");
  const Failure failure = OpenFailure(server->BaseUrl() + "/hop/3");
  EXPECT_FALSE(failure.retryable);
  EXPECT_TRUE(absl::StrContains(failure.message, "too many redirects"))
      << failure.message;
  EXPECT_EQ(CountTarget(*server, "/hop/0"), 1U);
}

TEST_F(AppleHttpIntegrationTest, ARefusedRedirectDeliversNoResponseHead) {
  const HttpFixtureServer* const server = Serve(RedirectChain(Pattern(2000)));
  ASSERT_NE(server, nullptr);
  HttpRequest request;
  request.url = server->BaseUrl() + "/hop/2";
  request.redirects.max_redirects = 1;
  const Outcome outcome = Request(std::move(request));
  const absl::Status error = outcome.error.value_or(absl::OkStatus());
  EXPECT_EQ(error.code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(error.message(), "too many redirects");
  EXPECT_FALSE(outcome.head.has_value());
  EXPECT_TRUE(outcome.body.empty());
  EXPECT_FALSE(outcome.metrics.has_value());
}

TEST_F(AppleHttpIntegrationTest, ASilentServerTripsTheIdleReadTimer) {
  const Flag closed = MakeFlag();
  const HttpFixtureServer* const server = Serve(SilentHandler(closed));
  ASSERT_NE(server, nullptr);
  ShortenTimeouts();
  const auto start = std::chrono::steady_clock::now();
  const Failure failure = OpenFailure(server->BaseUrl() + "/movie.mp4");
  EXPECT_EQ(failure.code, base::ErrorCode::kNetworkTimeout);
  EXPECT_GE(std::chrono::steady_clock::now() - start,
            std::chrono::milliseconds(500));
  EXPECT_TRUE(Settles(closed));
  EXPECT_EQ(server->Requests().size(), 1U);
}

TEST_F(AppleHttpIntegrationTest, AStalledBodyTripsTheIdleReadTimer) {
  const Content content = Pattern(100000);
  const Flag closed = MakeFlag();
  const HttpFixtureServer* const server =
      Serve(StalledBodyHandler(content, 20000, closed));
  ASSERT_NE(server, nullptr);
  ShortenTimeouts();
  const std::shared_ptr<source::DataSource> opened =
      Open(server->BaseUrl() + "/movie.mp4");
  ASSERT_NE(opened, nullptr);
  EXPECT_EQ(Read(*opened, 0, 20000), content->substr(0, 20000));
  const Failure failure = ReadFailure(*opened, 20000, 1000);
  EXPECT_EQ(failure.code, base::ErrorCode::kNetworkTimeout);
  EXPECT_TRUE(Settles(closed));
  EXPECT_EQ(server->Requests().size(), 1U);
}

TEST_F(AppleHttpIntegrationTest,
       ASeekDuringAResponseSupersedesItWithANewRange) {
  const Movie movie = BuildMovie();
  const Superseded first;
  gates_.push_back(first.resumed);
  const HttpFixtureServer* const server =
      Serve(StalledMovieHandler(movie.bytes, movie.burst, first));
  ASSERT_NE(server, nullptr);
  const std::shared_ptr<source::DataSource> opened =
      Open(server->BaseUrl() + "/movie.mp4");
  ASSERT_NE(opened, nullptr);
  demux::test::RecordingOutput output;
  demux::Mp4Demuxer demuxer(output);
  demuxer.SetSourceInfo(opened->Info().size, opened->Info().seekable);
  ASSERT_TRUE(Feed(demuxer, *opened, output, kPlayedBeforeSeek).ok());
  const size_t played = output.samples.size();
  const absl::StatusOr<uint64_t> target =
      SeekToSample(demuxer, output, kSeekSample);
  ASSERT_TRUE(target.ok()) << target.status();
  ASSERT_TRUE(Feed(demuxer, *opened, output, played + kPlayedAfterSeek).ok());
  output.samples.resize(played + kPlayedAfterSeek);

  EXPECT_EQ(*target, movie.file.expected[kSeekSample].offset);
  EXPECT_EQ(SampleIndices(output, movie.file), IndicesAcrossSeek(played));
  EXPECT_TRUE(Settles(first.finished));
  EXPECT_TRUE(first.closed->load());
  EXPECT_EQ(RangesOf(*server), (std::vector<std::string>{
                                   "", absl::StrCat("bytes=", *target, "-")}));
}

TEST_F(AppleHttpIntegrationTest, EveryRequestReportsItsTiming) {
  const Content content = Pattern(200000);
  const HttpFixtureServer* const server = Serve(FileHandler(content, true));
  ASSERT_NE(server, nullptr);
  const std::string url = server->BaseUrl() + "/movie.mp4";
  const Outcome outcome = Get(url);
  ASSERT_TRUE(outcome.metrics.has_value());
  const HttpMetrics metrics = outcome.metrics.value_or(HttpMetrics());
  ExpectWholeResponse(outcome, metrics, *content, url);
  ExpectOrderedTimes(metrics);
  ExpectArrivalsWithin(outcome.arrivals, metrics);
}

TEST_F(AppleHttpIntegrationTest, A503IsRetriedUntilTheSegmentArrives) {
  const HttpFixtureServer* const server =
      Serve(BusyHandler(2, {}, Pattern(40000)));
  ASSERT_NE(server, nullptr);
  ASSERT_TRUE(FetchSegments(*server, 2));
  EXPECT_TRUE(fetch_.sink->errors.empty());
  EXPECT_EQ(fetch_.sink->sequences, (std::vector<int64_t>{0, 1}));
  EXPECT_EQ(fetch_.observer->DelaysMs(fetch::RecoveryStep::kRetry),
            (std::vector<int64_t>{500, 1000}));
  const std::vector<int64_t> gaps = GapsMs(*server, "/v1/seg0.m4s");
  EXPECT_TRUE(EachAtLeast(gaps, {450, 900})) << absl::StrJoin(gaps, ", ");
  EXPECT_EQ(CountTarget(*server, "/v1/seg1.m4s"), 1U);
}

TEST_F(AppleHttpIntegrationTest, RetryAfterSetsTheDelayBeforeTheRetry) {
  const HttpFixtureServer* const server = Serve(
      BusyHandler(1, {{.name = "Retry-After", .value = "2"}}, Pattern(40000)));
  ASSERT_NE(server, nullptr);
  ASSERT_TRUE(FetchSegments(*server, 1));
  EXPECT_TRUE(fetch_.sink->errors.empty());
  EXPECT_EQ(fetch_.sink->sequences, (std::vector<int64_t>{0}));
  EXPECT_EQ(fetch_.observer->DelaysMs(fetch::RecoveryStep::kRetry),
            (std::vector<int64_t>{2000}));
  const std::vector<int64_t> gaps = GapsMs(*server, "/v1/seg0.m4s");
  EXPECT_TRUE(EachAtLeast(gaps, {1900})) << absl::StrJoin(gaps, ", ");
}

TEST_F(AppleHttpIntegrationTest, SegmentTransfersReportTheirTiming) {
  const Content segment = Pattern(150000);
  const HttpFixtureServer* const server = Serve(BusyHandler(0, {}, segment));
  ASSERT_NE(server, nullptr);
  ASSERT_TRUE(FetchSegments(*server, 1));
  EXPECT_TRUE(fetch_.sink->errors.empty());
  ASSERT_EQ(fetch_.timing->samples.size(), 1U);
  ExpectTransferSample(fetch_.timing->samples.front(), segment->size());
}

#ifdef LUX_APPLE_TLS_FIXTURE_DIR

test::FixtureTls Identity(std::string_view name) {
  return {
      .pkcs12_path = absl::StrCat(LUX_APPLE_TLS_FIXTURE_DIR, "/", name, ".p12"),
      .passphrase = "lux-fixture"};
}

HttpFixtureServer::Handler RedirectTo(std::string destination) {
  const Content location =
      std::make_shared<const std::string>(std::move(destination));
  return
      [location](FixtureConnection& connection, const FixtureRequest& request) {
        static_cast<void>(request);
        connection.Send(FixtureResponse(
            302, {{.name = "Location", .value = *location}}, ""));
      };
}

TEST_F(AppleHttpIntegrationTest, ATrustedCertificateServesOverTls) {
  const Content content = Pattern(50000);
  const HttpFixtureServer* const server =
      Serve(FileHandler(content, true), Identity("trusted"));
  ASSERT_NE(server, nullptr);
  const Outcome outcome = Get(server->BaseUrl() + "/movie.mp4");
  ASSERT_TRUE(outcome.metrics.has_value());
  const HttpMetrics metrics = outcome.metrics.value_or(HttpMetrics());
  EXPECT_EQ(outcome.body, *content);
  EXPECT_EQ(metrics.status, 200);
  EXPECT_TRUE(metrics.tls.has_value());
  EXPECT_GE(metrics.tls.value_or(-absl::InfiniteDuration()),
            absl::ZeroDuration());
  EXPECT_LE(metrics.tls.value_or(absl::InfiniteDuration()),
            metrics.connect.value_or(absl::ZeroDuration()));
}

TEST_F(AppleHttpIntegrationTest, AnHttpsToHttpRedirectIsRefused) {
  const HttpFixtureServer* const plain =
      Serve(FileHandler(Pattern(300), false));
  ASSERT_NE(plain, nullptr);
  const HttpFixtureServer* const secure =
      Serve(RedirectTo(plain->BaseUrl() + "/movie.mp4"), Identity("trusted"));
  ASSERT_NE(secure, nullptr);
  const Failure failure = OpenFailure(secure->BaseUrl() + "/movie.mp4");
  EXPECT_FALSE(failure.retryable);
  EXPECT_TRUE(
      absl::StrContains(failure.message, "HTTPS to HTTP redirect refused"))
      << failure.message;
  EXPECT_EQ(secure->Requests().size(), 1U);
  EXPECT_EQ(plain->Connections(), 0U);
}

TEST_F(AppleHttpIntegrationTest,
       ASelfSignedCertificateFailsTheTransportWithATlsError) {
  const HttpFixtureServer* const server =
      Serve(FileHandler(Pattern(100), true), Identity("untrusted"));
  ASSERT_NE(server, nullptr);
  const Outcome outcome = Get(server->BaseUrl() + "/movie.mp4");
  const absl::Status error = outcome.error.value_or(absl::OkStatus());
  EXPECT_EQ(error.code(), absl::StatusCode::kUnauthenticated);
  EXPECT_TRUE(absl::StartsWith(error.message(), "TLS: ")) << error;
  EXPECT_FALSE(outcome.head.has_value());
  EXPECT_EQ(server->Connections(), 1U);
  EXPECT_TRUE(server->Requests().empty());
}

TEST_F(AppleHttpIntegrationTest,
       ASelfSignedCertificateFailsTheSourceWithoutARetry) {
  const HttpFixtureServer* const server =
      Serve(FileHandler(Pattern(100), true), Identity("untrusted"));
  ASSERT_NE(server, nullptr);
  const Failure failure = OpenFailure(server->BaseUrl() + "/movie.mp4");
  EXPECT_FALSE(failure.retryable);
  EXPECT_EQ(failure.status, "UNAUTHENTICATED");
  EXPECT_TRUE(absl::StrContains(failure.message, "TLS: ")) << failure.message;
  EXPECT_EQ(server->Connections(), 1U);
  EXPECT_TRUE(server->Requests().empty());
}

TEST_F(AppleHttpIntegrationTest, ATlsFailureIsFatalToASegmentWithoutARetry) {
  const HttpFixtureServer* const server =
      Serve(FileHandler(Pattern(100), true), Identity("untrusted"));
  ASSERT_NE(server, nullptr);
  ASSERT_TRUE(FetchSegments(*server, 1));
  EXPECT_EQ(fetch_.sink->errors.size(), 1U);
  EXPECT_TRUE(fetch_.sink->sequences.empty());
  EXPECT_EQ(fetch_.observer->Count(fetch::RecoveryStep::kRetry), 0U);
  EXPECT_EQ(fetch_.observer->Count(fetch::RecoveryStep::kFatal), 1U);
  EXPECT_EQ(server->Connections(), 1U);
}

#endif

}
}
