#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "antumbra/apps/lux-cli/task_queue.h"
#include "gtest/gtest.h"
#include "http_test_server.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/port.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"
#include "umbra/observability/trace.h"
#include "umbra/player/events.h"
#include "umbra/player/media_error.h"
#include "umbra/player/media_state.h"
#include "umbra/player/observability.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings.h"

namespace penumbra::desktop {
namespace {

using test::HttpTestServer;
using test::ServerConnection;
using test::ServerRequest;
using umbra::base::ErrorCode;

constexpr std::string_view kKeyIdHex = "a7e61c373e219033c21091fa607bf3b8";
constexpr std::string_view kKeyHex = "76a6c65c5ea762046bd749a2e632ccbb";
constexpr std::string_view kOtherKeyHex = "76a6c65c5ea762046bd749a2e632ccba";
constexpr std::string_view kOtherKeyIdHex = "000102030405060708090a0b0c0d0e0f";
constexpr std::string_view kKeyIdBase64Url = "p-YcNz4hkDPCEJH6YHvzuA";
constexpr std::string_view kKeyBase64Url = "dqbGXF6nYgRr10mi5jLMuw";
constexpr std::string_view kOtherKeyIdBase64Url = "AAECAwQFBgcICQoLDA0ODw";

constexpr int64_t kCbcsClearLeadUs = 1'000'000;
constexpr std::size_t kMinimumComparedFrames = 50;
constexpr std::chrono::seconds kPlaybackLimit{60};

std::string Entry(std::string_view key_id, std::string_view key) {
  return absl::StrCat(key_id, ":", key);
}

std::string Jwk(std::string_view key_type, std::string_view key_id) {
  return absl::StrCat(R"({"keys":[{"kty":")", key_type, R"(","kid":")", key_id,
                      R"(","k":")", kKeyBase64Url,
                      R"("}],"type":"temporary"})");
}

std::string RawKey() {
  std::string raw;
  EXPECT_TRUE(absl::HexStringToBytes(kKeyHex, &raw));
  return raw;
}

std::vector<std::string> ExposedForms(std::string_view captured) {
  const std::string raw = RawKey();
  const std::string lower = absl::AsciiStrToLower(captured);
  std::vector<std::string> found;
  if (captured.find(raw) != std::string_view::npos) {
    found.emplace_back("raw bytes");
  }
  if (lower.find(kKeyHex) != std::string::npos) {
    found.emplace_back("hexadecimal");
  }
  if (captured.find(kKeyBase64Url) != std::string_view::npos) {
    found.emplace_back("base64url");
  }
  std::string base64 = absl::Base64Escape(raw);
  base64.erase(base64.find_last_not_of('=') + 1);
  if (base64 != kKeyBase64Url &&
      captured.find(base64) != std::string_view::npos) {
    found.emplace_back("base64");
  }
  return found;
}

class Capture {
 public:
  void Add(const std::string& channel, std::string_view line) {
    const std::scoped_lock lock(mutex_);
    absl::StrAppend(&channels_[channel], line, "\n");
  }

  [[nodiscard]] std::string Channel(const std::string& name) const {
    const std::scoped_lock lock(mutex_);
    const auto found = channels_.find(name);
    return found == channels_.end() ? std::string() : found->second;
  }

  void ExpectNoKey() const {
    const std::scoped_lock lock(mutex_);
    for (const auto& [name, text] : channels_) {
      EXPECT_EQ(ExposedForms(text), std::vector<std::string>())
          << "the key is exposed in the " << name << " channel";
    }
  }

 private:
  mutable std::mutex mutex_;
  std::map<std::string, std::string> channels_;
};

std::string Describe(const umbra::base::ErrorDetail& detail) {
  std::string text;
  for (const umbra::base::ErrorDetail* item = &detail; item != nullptr;
       item = item->cause.get()) {
    absl::StrAppend(&text, "code=", static_cast<int>(item->code),
                    " category=", static_cast<int>(item->category));
    for (const auto& [name, value] : item->context) {
      absl::StrAppend(&text, " ", name, "=", value);
    }
    absl::StrAppend(&text, ";");
  }
  return text;
}

std::string Describe(const umbra::player::DrmSessionInfo& session) {
  std::string text = absl::StrCat(session.key_system, " ", session.session_id);
  for (const umbra::player::KeyStatusEntry& status : session.key_statuses) {
    absl::StrAppend(&text, " ",
                    absl::BytesToHexString(std::string_view(
                        reinterpret_cast<const char*>(status.key_id.data()),
                        status.key_id.size())),
                    "=", umbra::player::KeyStatusName(status.status));
  }
  return text;
}

std::vector<std::string> EveryCategory() {
  std::vector<std::string> names;
  names.reserve(umbra::observability::kCategoryCount);
  for (std::size_t index = 0; index < umbra::observability::kCategoryCount;
       ++index) {
    names.emplace_back(umbra::observability::CategoryName(
        static_cast<umbra::observability::Category>(index)));
  }
  return names;
}

struct Frames {
  std::mutex mutex;
  std::map<int64_t, std::string> digests;
};

struct Scenario {
  std::string fixture = "cenc_video.mp4";
  std::optional<umbra::player::SettingValue> keys;
  std::string licence_server;
  std::string planted_log;
};

struct Outcome {
  std::shared_ptr<Capture> capture = std::make_shared<Capture>();
  std::map<int64_t, std::string> frames;
  std::optional<umbra::base::ErrorDetail> error;
  std::optional<umbra::base::ErrorDetail> setting_error;
  std::vector<umbra::player::DrmSessionInfo> session_updates;
  bool ended = false;
  bool protected_content = false;
};

std::string FixtureUrl(const std::string& fixture) {
  const std::string path =
      (std::filesystem::path(LUX_DEMUX_FIXTURE_DIR) / fixture).generic_string();
  return absl::StrCat(path.starts_with('/') ? "file://" : "file:///", path);
}

void Run(const Scenario& scenario, Outcome& outcome) {
  const std::shared_ptr<Capture> capture = outcome.capture;
  auto frames = std::make_shared<Frames>();
  DesktopPortOptions port_options;
  port_options.headless = true;
  port_options.decoded_video_capture =
      [frames](const DecodedVideoFrame& frame) {
        const std::scoped_lock lock(frames->mutex);
        frames->digests[frame.presentation_time.InMicroseconds()] =
            decode_test::DigestVideoFrame(frame);
      };
  absl::StatusOr<std::unique_ptr<Port>> port =
      CreatePort(std::move(port_options));
  ASSERT_TRUE(port.ok()) << port.status();

  lux::cli::TaskQueue queue;
  umbra::player::PlayerOptions options;
  options.headless = true;
  options.post_task = [&queue](std::function<void()> task,
                               std::chrono::microseconds delay) {
    queue.Post(std::move(task), delay);
  };
  options.runs_on_sequence = [&queue] { return queue.RunsOnCurrentSequence(); };
  options.on_events_available = [&queue] { queue.Post([] {}, {}); };
  options.log_sink = [capture](const umbra::player::LogRecord& record) {
    std::string line = record.message;
    for (const auto& [name, value] : record.fields) {
      absl::StrAppend(&line, " ", name, "=", value);
    }
    capture->Add("player log", line);
  };
  options.trace_sink = [capture](const umbra::player::TraceRecord& record) {
    capture->Add("player trace", absl::StrCat(record.name, " ", record.value));
  };
  options.evidence_sink = [capture](std::string_view line) {
    capture->Add("evidence", line);
  };
  std::unique_ptr<umbra::player::Player> player =
      umbra::player::internal::PlayerAccess::CreateWithPort(std::move(options),
                                                            *std::move(port));
  ASSERT_NE(player, nullptr);

  const auto set = [&](std::string_view name,
                       const umbra::player::SettingValue& value) {
    const std::optional<umbra::base::ErrorDetail> refused =
        player->settings().Set(name, value);
    if (refused.has_value()) {
      outcome.setting_error = refused;
      capture->Add("setting error", Describe(*refused));
    }
    queue.RunReady();
  };
  set("observability.log.level", std::string("verbose"));
  set("observability.log.categories", EveryCategory());
  set("observability.trace.categories", EveryCategory());
  set("decode.prefer_hardware", std::string("never"));
  set("network.retry.max_attempts", std::int64_t{1});
  ASSERT_FALSE(outcome.setting_error.has_value())
      << Describe(*outcome.setting_error);
  if (!scenario.licence_server.empty()) {
    set("drm.servers.org_w3_clearkey", scenario.licence_server);
  }
  if (scenario.keys.has_value()) {
    set("drm.clearkey.keys", *scenario.keys);
  }
  if (!scenario.planted_log.empty()) {
    LUX_LOG(kDrm, kWarning) << scenario.planted_log;
  }

  {
    const umbra::player::Subscription warnings =
        player->AddEventListener<umbra::player::WarningEvent>(
            [capture](const umbra::player::WarningEvent& event) {
              capture->Add("warning", Describe(event.detail));
            });
    const umbra::player::Subscription errors =
        player->AddEventListener<umbra::player::ErrorEvent>(
            [capture](const umbra::player::ErrorEvent& event) {
              capture->Add("error event",
                           absl::StrCat(event.error.message(), " ",
                                        Describe(event.error.detail())));
            });
    const umbra::player::Subscription statuses =
        player->AddEventListener<umbra::player::KeyStatusChangeEvent>(
            [capture](const umbra::player::KeyStatusChangeEvent& event) {
              capture->Add("key status event", Describe(event.session));
            });
    const umbra::player::Subscription updates =
        player->AddEventListener<umbra::player::DrmSessionUpdateEvent>(
            [capture,
             &outcome](const umbra::player::DrmSessionUpdateEvent& event) {
              outcome.session_updates.push_back(event.session);
              capture->Add("session update event", Describe(event.session));
            });

    player->set_src(FixtureUrl(scenario.fixture));
    player->Load();
    bool started = false;
    const auto deadline = std::chrono::steady_clock::now() + kPlaybackLimit;
    while (!player->ended() && !player->error().has_value() &&
           std::chrono::steady_clock::now() < deadline) {
      queue.RunReady();
      player->DispatchEvents();
      if (!started &&
          player->ready_state() >= umbra::player::ReadyState::kHaveMetadata) {
        started = true;
        player->Play([](const auto&) {});
      }
      outcome.protected_content =
          outcome.protected_content ||
          umbra::player::internal::PlayerAccess::ShowsProtectedContent(*player);
      queue.Wait();
    }
    queue.RunReady();
    player->DispatchEvents();

    outcome.ended = player->ended();
    if (const std::optional<umbra::player::MediaError> error =
            player->error()) {
      outcome.error = error->detail();
      capture->Add("media error", absl::StrCat(error->message(), " ",
                                               Describe(error->detail())));
    }
  }
  player.reset();
  queue.RunReady();
  capture->Add("trace dump", umbra::observability::FormatTrace(
                                 umbra::observability::DumpTrace()));
  const std::scoped_lock lock(frames->mutex);
  outcome.frames = frames->digests;
}

Outcome Play(const Scenario& scenario) {
  Outcome outcome;
  ::testing::internal::CaptureStderr();
  Run(scenario, outcome);
  outcome.capture->Add("stderr", ::testing::internal::GetCapturedStderr());
  return outcome;
}

std::size_t MatchingFrames(const Outcome& first, const Outcome& second) {
  std::size_t matching = 0;
  for (const auto& [time_us, digest] : first.frames) {
    const auto found = second.frames.find(time_us);
    if (time_us >= kCbcsClearLeadUs && found != second.frames.end() &&
        found->second == digest) {
      ++matching;
    }
  }
  return matching;
}

std::size_t ComparedFrames(const Outcome& first, const Outcome& second) {
  return static_cast<std::size_t>(
      std::ranges::count_if(first.frames, [&second](const auto& frame) {
        return frame.first >= kCbcsClearLeadUs &&
               second.frames.contains(frame.first);
      }));
}

void ExpectPopulated(const Outcome& outcome) {
  EXPECT_NE(outcome.capture->Channel("evidence"), "");
  EXPECT_NE(outcome.capture->Channel("player log"), "");
  EXPECT_NE(outcome.capture->Channel("player trace"), "");
#if LUX_TRACE_ENABLED
  EXPECT_NE(outcome.capture->Channel("trace dump").find("playback.state"),
            std::string::npos);
#endif
}

void ExpectDecrypted(const Outcome& cenc, const Outcome& cbcs) {
  for (const Outcome* outcome : {&cenc, &cbcs}) {
    EXPECT_TRUE(outcome->ended);
    EXPECT_FALSE(outcome->error.has_value())
        << outcome->capture->Channel("media error");
    EXPECT_TRUE(outcome->protected_content);
    ExpectPopulated(*outcome);
    EXPECT_NE(outcome->capture->Channel("evidence").find("\"ended\""),
              std::string::npos);
  }
  EXPECT_GE(ComparedFrames(cenc, cbcs), kMinimumComparedFrames);
  EXPECT_EQ(MatchingFrames(cenc, cbcs), ComparedFrames(cenc, cbcs));
}

TEST(ClearKeyRedactionTest, TheScanFindsEveryFormOfTheKey) {
  const std::string raw = RawKey();
  ASSERT_EQ(raw.size(), 16U);
  ASSERT_EQ(absl::WebSafeBase64Escape(raw), kKeyBase64Url);
  EXPECT_EQ(ExposedForms(absl::StrCat("key ", raw, " end")),
            std::vector<std::string>{"raw bytes"});
  EXPECT_EQ(ExposedForms(absl::StrCat("key ", kKeyHex, " end")),
            std::vector<std::string>{"hexadecimal"});
  EXPECT_EQ(ExposedForms(absl::AsciiStrToUpper(kKeyHex)),
            std::vector<std::string>{"hexadecimal"});
  EXPECT_EQ(ExposedForms(Jwk("oct", kKeyIdBase64Url)),
            std::vector<std::string>{"base64url"});
  EXPECT_EQ(ExposedForms(Entry(kKeyIdHex, kOtherKeyHex)),
            std::vector<std::string>());
}

TEST(ClearKeyRedactionTest, TheCaptureSeesAKeyWrittenToTheEngineLog) {
  const Outcome outcome = Play({.fixture = "cenc_video.mp4",
                                .keys = {},
                                .licence_server = {},
                                .planted_log = std::string(kKeyHex)});
  EXPECT_EQ(ExposedForms(outcome.capture->Channel("stderr")),
            std::vector<std::string>{"hexadecimal"});
}

TEST(ClearKeyRedactionTest, DirectKeysDecryptWithoutExposingTheKey) {
  const std::vector<std::string> keys = {Entry(kKeyIdHex, kKeyHex)};
  const Outcome cenc = Play({.fixture = "cenc_video.mp4",
                             .keys = keys,
                             .licence_server = {},
                             .planted_log = {}});
  const Outcome cbcs = Play({.fixture = "cbcs_video.mp4",
                             .keys = keys,
                             .licence_server = {},
                             .planted_log = {}});
  ExpectDecrypted(cenc, cbcs);
  cenc.capture->ExpectNoKey();
  cbcs.capture->ExpectNoKey();

  const Outcome wrong_key =
      Play({.fixture = "cenc_video.mp4",
            .keys = std::vector<std::string>{Entry(kKeyIdHex, kOtherKeyHex)},
            .licence_server = {},
            .planted_log = {}});
  EXPECT_EQ(MatchingFrames(wrong_key, cbcs), 0U)
      << "a wrong key decodes the same frames, so matching frames do not show "
         "that decryption worked";
  wrong_key.capture->ExpectNoKey();
}

TEST(ClearKeyRedactionTest, ALicenceReplyDecryptsWithoutExposingTheKey) {
  auto server = HttpTestServer::Start(false, [](ServerConnection& connection,
                                                const ServerRequest&) {
    test::SendResponse(connection, 200,
                       {{.name = "Content-Type", .value = "application/json"}},
                       Jwk("oct", kKeyIdBase64Url));
  });
  ASSERT_TRUE(server.ok()) << server.status();
  const std::string url = (*server)->BaseUrl() + "/licence";

  const Outcome cenc = Play({.fixture = "cenc_video.mp4",
                             .keys = {},
                             .licence_server = url,
                             .planted_log = {}});
  const Outcome cbcs = Play({.fixture = "cbcs_video.mp4",
                             .keys = {},
                             .licence_server = url,
                             .planted_log = {}});

  ExpectDecrypted(cenc, cbcs);
  EXPECT_EQ((*server)->Requests().size(), 2U);
  for (const Outcome* outcome : {&cenc, &cbcs}) {
    ASSERT_EQ(outcome->session_updates.size(), 1U);
    EXPECT_NE(outcome->capture->Channel("key status event").find("=usable"),
              std::string::npos);
    outcome->capture->ExpectNoKey();
  }
  (*server)->Stop();
}

struct RefusedSetting {
  std::string name;
  umbra::player::SettingValue keys;
  std::optional<ErrorCode> playback_error;
};

TEST(ClearKeyRedactionTest, RefusedKeySettingsDoNotExposeTheKey) {
  const std::string usable = Entry(kKeyIdHex, kKeyHex);
  const std::vector<RefusedSetting> cases = {
      {.name = "a key ID the stream does not use",
       .keys = std::vector<std::string>{Entry(kOtherKeyIdHex, kKeyHex)},
       .playback_error = ErrorCode::kDrmBackendOperationFailed},
      {.name = "an entry with a trailing digit",
       .keys = std::vector<std::string>{usable + "0"},
       .playback_error = ErrorCode::kDrmConfigurationUnsupported},
      {.name = "a key ID listed twice",
       .keys = std::vector<std::string>{usable, usable},
       .playback_error = ErrorCode::kDrmConfigurationUnsupported},
      {.name = "a string where a list belongs",
       .keys = usable,
       .playback_error = std::nullopt},
  };
  for (const RefusedSetting& refused : cases) {
    SCOPED_TRACE(refused.name);
    const Outcome outcome = Play({.fixture = "cenc_video.mp4",
                                  .keys = refused.keys,
                                  .licence_server = {},
                                  .planted_log = {}});
    if (refused.playback_error.has_value()) {
      ASSERT_TRUE(outcome.error.has_value());
      EXPECT_EQ(outcome.error->code, *refused.playback_error);
      EXPECT_NE(outcome.capture->Channel("error event"), "");
      ExpectPopulated(outcome);
    } else {
      EXPECT_TRUE(outcome.setting_error.has_value());
    }
    outcome.capture->ExpectNoKey();
  }
}

struct RefusedReply {
  std::string name;
  int status;
  std::string body;
  ErrorCode error;
};

TEST(ClearKeyRedactionTest, RefusedLicenceRepliesDoNotExposeTheKey) {
  const std::string usable = Jwk("oct", kKeyIdBase64Url);
  const std::vector<RefusedReply> cases = {
      {.name = "an HTTP failure whose body echoes the licence",
       .status = 500,
       .body = usable,
       .error = ErrorCode::kDrmLicenseRequestFailed},
      {.name = "a licence for another key ID",
       .status = 200,
       .body = Jwk("oct", kOtherKeyIdBase64Url),
       .error = ErrorCode::kDrmLicenseResponseInvalid},
      {.name = "a truncated licence",
       .status = 200,
       .body = usable.substr(0, usable.size() - 1),
       .error = ErrorCode::kDrmLicenseResponseInvalid},
      {.name = "a licence with another key type",
       .status = 200,
       .body = Jwk("RSA", kKeyIdBase64Url),
       .error = ErrorCode::kDrmLicenseResponseInvalid},
  };
  for (const RefusedReply& reply : cases) {
    SCOPED_TRACE(reply.name);
    auto server = HttpTestServer::Start(
        false, [&reply](ServerConnection& connection, const ServerRequest&) {
          test::SendResponse(connection, reply.status, {}, reply.body);
        });
    ASSERT_TRUE(server.ok()) << server.status();
    const Outcome outcome =
        Play({.fixture = "cenc_video.mp4",
              .keys = {},
              .licence_server = (*server)->BaseUrl() + "/licence",
              .planted_log = {}});
    EXPECT_FALSE((*server)->Requests().empty());
    ASSERT_TRUE(outcome.error.has_value());
    EXPECT_EQ(outcome.error->code, reply.error);
    EXPECT_NE(outcome.capture->Channel("error event"), "");
    ExpectPopulated(outcome);
    outcome.capture->ExpectNoKey();
    (*server)->Stop();
  }
}

}
}
