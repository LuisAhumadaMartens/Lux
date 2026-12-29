#include "umbra/fetch/content_steering.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/base/json.h"
#include "umbra/base/sequence_checker.h"
#include "umbra/base/task_runner.h"

namespace umbra::fetch {

namespace {

const base::JsonValue* Member(const base::JsonValue::Object& object,
                              std::string_view key) {
  const auto found = std::ranges::find_if(
      object, [key](const auto& entry) { return entry.key == key; });
  return found == object.end() ? nullptr : &found->value;
}

absl::StatusOr<std::string> StringMember(const base::JsonValue::Object& object,
                                         std::string_view key, bool required) {
  const base::JsonValue* value = Member(object, key);
  if (value == nullptr && !required) {
    return std::string();
  }
  if (value == nullptr || !std::holds_alternative<std::string>(value->value)) {
    return absl::InvalidArgumentError("invalid steering JSON string field");
  }
  return std::get<std::string>(value->value);
}

absl::Status ParsePriority(const base::JsonValue::Object& object,
                           SteeringManifest& result) {
  const base::JsonValue* priority = Member(object, "PATHWAY-PRIORITY");
  if (priority == nullptr ||
      !std::holds_alternative<base::JsonValue::Array>(priority->value)) {
    return absl::InvalidArgumentError("invalid steering pathway priority");
  }
  for (const base::JsonValue& entry :
       std::get<base::JsonValue::Array>(priority->value)) {
    if (!std::holds_alternative<std::string>(entry.value) ||
        std::get<std::string>(entry.value).find('\n') != std::string::npos) {
      return absl::InvalidArgumentError("invalid steering pathway priority");
    }
    result.pathway_priority.push_back(std::get<std::string>(entry.value));
  }
  return absl::OkStatus();
}

absl::StatusOr<PathwayClone> ParseClone(const base::JsonValue& entry) {
  if (!std::holds_alternative<base::JsonValue::Object>(entry.value)) {
    return absl::InvalidArgumentError("invalid steering pathway clone");
  }
  const auto& clone_fields = std::get<base::JsonValue::Object>(entry.value);
  auto base = StringMember(clone_fields, "BASE-ID", true);
  auto id = StringMember(clone_fields, "ID", true);
  const base::JsonValue* replacement = Member(clone_fields, "URI-REPLACEMENT");
  if (!base.ok() || !id.ok() || id->find('\n') != std::string::npos ||
      replacement == nullptr ||
      !std::holds_alternative<base::JsonValue::Object>(replacement->value)) {
    return absl::InvalidArgumentError("invalid steering pathway clone");
  }
  const auto& fields = std::get<base::JsonValue::Object>(replacement->value);
  auto host = StringMember(fields, "HOST", false);
  if (!host.ok()) {
    return host.status();
  }
  PathwayClone clone{.base_id = std::move(*base),
                     .id = std::move(*id),
                     .host = std::move(*host),
                     .query_parameters = {}};
  const base::JsonValue* params = Member(fields, "PARAMS");
  if (params == nullptr) {
    return clone;
  }
  if (!std::holds_alternative<base::JsonValue::Object>(params->value)) {
    return absl::InvalidArgumentError("invalid steering clone params");
  }
  for (const auto& [key, value] :
       std::get<base::JsonValue::Object>(params->value)) {
    if (!std::holds_alternative<std::string>(value.value)) {
      return absl::InvalidArgumentError("invalid steering clone params");
    }
    clone.query_parameters.emplace_back(key,
                                        std::get<std::string>(value.value));
  }
  return clone;
}

absl::Status ParseClones(const base::JsonValue::Object& object,
                         SteeringManifest& result) {
  const base::JsonValue* clones = Member(object, "PATHWAY-CLONES");
  if (clones == nullptr) {
    return absl::OkStatus();
  }
  if (!std::holds_alternative<base::JsonValue::Array>(clones->value)) {
    return absl::InvalidArgumentError("invalid steering pathway clones");
  }
  for (const base::JsonValue& entry :
       std::get<base::JsonValue::Array>(clones->value)) {
    auto clone = ParseClone(entry);
    if (!clone.ok()) {
      return clone.status();
    }
    result.pathway_clones.push_back(std::move(*clone));
  }
  return absl::OkStatus();
}

absl::StatusOr<SteeringManifest> ParseManifestObject(
    const base::JsonValue::Object& object) {
  const base::JsonValue* version = Member(object, "VERSION");
  const base::JsonValue* ttl = Member(object, "TTL");
  if (version == nullptr || ttl == nullptr) {
    return absl::InvalidArgumentError("invalid steering JSON fields");
  }
  const auto* version_literal = std::get_if<base::JsonNumber>(&version->value);
  const auto* ttl_literal = std::get_if<base::JsonNumber>(&ttl->value);
  if (version_literal == nullptr || ttl_literal == nullptr) {
    return absl::InvalidArgumentError("invalid steering JSON fields");
  }
  const std::optional<int64_t> version_value = version_literal->AsInt64();
  const std::optional<int64_t> ttl_value = ttl_literal->AsInt64();
  if (!version_value.has_value() || !ttl_value.has_value()) {
    return absl::InvalidArgumentError("invalid steering JSON fields");
  }
  const int64_t version_number = *version_value;
  const int64_t ttl_seconds = *ttl_value;
  if (version_number > std::numeric_limits<int>::max() || ttl_seconds < 0) {
    return absl::InvalidArgumentError("invalid steering JSON values");
  }
  SteeringManifest result;
  result.version = static_cast<int>(version_number);
  result.ttl = absl::Seconds(ttl_seconds);
  auto reload = StringMember(object, "RELOAD-URI", false);
  if (!reload.ok()) {
    return reload.status();
  }
  result.reload_uri = std::move(*reload);
  if (absl::Status status = ParsePriority(object, result); !status.ok()) {
    return status;
  }
  if (absl::Status status = ParseClones(object, result); !status.ok()) {
    return status;
  }
  if (absl::Status status = ValidateSteeringManifest(result); !status.ok()) {
    return status;
  }
  return result;
}

}

absl::StatusOr<SteeringManifest> JsonSteeringParser::Parse(
    const penumbra::SharedBytes& bytes) {
  if (bytes.size() > (size_t{1} << 20)) {
    return absl::ResourceExhaustedError("steering manifest is too large");
  }
  const auto data = bytes.span();
  auto parsed = base::ParseJson(
      std::string_view(reinterpret_cast<const char*>(data.data()), data.size()),
      base::JsonLimits{.max_nesting = 32, .max_entries = 4096});
  if (!parsed.ok() ||
      !std::holds_alternative<base::JsonValue::Object>(parsed->value)) {
    return absl::InvalidArgumentError("invalid steering JSON object");
  }
  return ParseManifestObject(std::get<base::JsonValue::Object>(parsed->value));
}

absl::Status ValidateSteeringManifest(const SteeringManifest& manifest) {
  if (manifest.version != kSteeringManifestVersion) {
    return absl::InvalidArgumentError(absl::StrCat(
        "unsupported steering manifest version ", manifest.version));
  }
  if (manifest.ttl < absl::ZeroDuration()) {
    return absl::InvalidArgumentError("steering TTL must not be negative");
  }
  std::set<std::string> seen;
  for (const std::string& pathway : manifest.pathway_priority) {
    if (pathway.empty() || !seen.insert(pathway).second) {
      return absl::InvalidArgumentError(
          "steering priority needs distinct nonempty pathway identifiers");
    }
  }
  return absl::OkStatus();
}

class SteeringClient::Impl : public std::enable_shared_from_this<Impl> {
 public:
  Impl(SteeringClientDependencies dependencies, SteeringClientConfig config)
      : deps_(std::move(dependencies)),
        config_(std::move(config)),
        uri_(config_.uri) {}

  void Start();
  void Stop();
  void Poll(uint64_t epoch);
  void HandleResult(uint64_t epoch, const absl::Status& status,
                    const penumbra::SharedBytes& body);

  [[nodiscard]] uint64_t PollCount() const { return poll_count_; }

 private:
  class Callbacks;

  void Schedule(absl::Duration delay);
  void Fail(const absl::Status& status);
  [[nodiscard]] std::string RequestUri() const;

  SteeringClientDependencies deps_;
  SteeringClientConfig config_;
  std::string uri_;
  uint64_t epoch_ = 0;
  uint64_t poll_count_ = 0;
  bool running_ = false;
  std::unique_ptr<penumbra::HttpRequestHandle> handle_;
  base::SequenceChecker sequence_;
};

class SteeringClient::Impl::Callbacks final
    : public penumbra::HttpTransportCallbacks {
 public:
  Callbacks(std::weak_ptr<Impl> impl,
            std::shared_ptr<base::SequencedTaskRunner> runner, uint64_t epoch,
            size_t max_body_bytes)
      : impl_(std::move(impl)),
        runner_(std::move(runner)),
        epoch_(epoch),
        max_body_bytes_(max_body_bytes) {}

  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    http_status_ = head.status;
    return absl::OkStatus();
  }

  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    const size_t size = chunk.data.size();
    if (body_.size() + size > max_body_bytes_) {
      overflow_ = true;
      return absl::OkStatus();
    }
    const std::span<const uint8_t> bytes = chunk.data.span();
    body_.insert(body_.end(), bytes.begin(), bytes.end());
    return absl::OkStatus();
  }

  absl::Status OnComplete(
      [[maybe_unused]] penumbra::HttpMetrics metrics) override {
    absl::Status status = absl::OkStatus();
    if (overflow_) {
      status = absl::ResourceExhaustedError("steering manifest is too large");
    } else if (http_status_ < 200 || http_status_ > 299) {
      status = absl::UnavailableError(
          absl::StrCat("steering manifest HTTP status ", http_status_));
    }
    Post(std::move(status), penumbra::SharedBytes::Adopt(std::move(body_)));
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status error) override {
    Post(std::move(error), penumbra::SharedBytes());
    return absl::OkStatus();
  }

 private:
  void Post(absl::Status status, penumbra::SharedBytes body) {
    runner_->PostTask([impl = impl_, epoch = epoch_, status = std::move(status),
                       body = std::move(body)]() mutable {
      if (const std::shared_ptr<Impl> target = impl.lock()) {
        target->HandleResult(epoch, status, body);
      }
    });
  }

  std::weak_ptr<Impl> impl_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  uint64_t epoch_;
  size_t max_body_bytes_;
  int http_status_ = 0;
  bool overflow_ = false;
  std::vector<uint8_t> body_;
};

void SteeringClient::Impl::Start() {
  assert(sequence_.CalledOnValidSequence());
  if (running_) {
    return;
  }
  running_ = true;
  ++epoch_;
  Poll(epoch_);
}

void SteeringClient::Impl::Stop() {
  assert(sequence_.CalledOnValidSequence());
  running_ = false;
  ++epoch_;
  if (handle_ != nullptr) {
    handle_->Cancel();
    handle_.reset();
  }
}

void SteeringClient::Impl::Schedule(absl::Duration delay) {
  const uint64_t epoch = epoch_;
  deps_.runner->PostDelayedTask(
      [weak = weak_from_this(), epoch] {
        if (const std::shared_ptr<Impl> target = weak.lock()) {
          target->Poll(epoch);
        }
      },
      delay);
}

void SteeringClient::Impl::Poll(uint64_t epoch) {
  assert(sequence_.CalledOnValidSequence());
  if (!running_ || epoch != epoch_) {
    return;
  }
  ++poll_count_;
  penumbra::HttpRequest request;
  request.url = RequestUri();
  request.request_class = penumbra::RequestClass::kManifest;
  request.priority = penumbra::RequestPriority::kHigh;
  request.connect_timeout = config_.connect_timeout;
  auto callbacks = std::make_shared<Callbacks>(weak_from_this(), deps_.runner,
                                               epoch_, config_.max_body_bytes);
  auto started = deps_.transport->Start(std::move(request), callbacks);
  if (!started.ok()) {
    Fail(started.status());
    return;
  }
  handle_ = *std::move(started);
}

std::string SteeringClient::Impl::RequestUri() const {
  std::string result = uri_;
  const size_t fragment_position = result.find('#');
  const std::string fragment = fragment_position == std::string::npos
                                   ? std::string()
                                   : result.substr(fragment_position);
  if (fragment_position != std::string::npos) {
    result.resize(fragment_position);
  }
  const auto append = [&result](std::string_view key, std::string_view value) {
    result.push_back(result.find('?') == std::string::npos ? '?' : '&');
    result.append(key);
    result.push_back('=');
    for (const unsigned char character : value) {
      if ((character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z') ||
          (character >= '0' && character <= '9') || character == '-' ||
          character == '_' || character == '.' || character == '~') {
        result.push_back(static_cast<char>(character));
      } else {
        constexpr std::array<char, 16> kHex = {'0', '1', '2', '3', '4', '5',
                                               '6', '7', '8', '9', 'A', 'B',
                                               'C', 'D', 'E', 'F'};
        result.push_back('%');
        result.push_back(kHex.at(character >> 4));
        result.push_back(kHex.at(character & 0x0f));
      }
    }
  };
  if (!config_.pathway_id.empty()) {
    append("_HLS_pathway", config_.pathway_id);
  }
  if (config_.throughput_bps.has_value()) {
    const std::string value = std::to_string(*config_.throughput_bps);
    append("_HLS_throughput", value);
  }
  result.append(fragment);
  return result;
}

void SteeringClient::Impl::Fail(const absl::Status& status) {
  handle_.reset();
  deps_.listener->OnSteeringFailure(status);
  Schedule(config_.failure_retry);
}

void SteeringClient::Impl::HandleResult(uint64_t epoch,
                                        const absl::Status& status,
                                        const penumbra::SharedBytes& body) {
  assert(sequence_.CalledOnValidSequence());
  if (!running_ || epoch != epoch_) {
    return;
  }
  handle_.reset();
  if (!status.ok()) {
    Fail(status);
    return;
  }
  absl::StatusOr<SteeringManifest> parsed = deps_.parser->Parse(body);
  if (parsed.ok()) {
    if (absl::Status valid = ValidateSteeringManifest(*parsed); !valid.ok()) {
      parsed = std::move(valid);
    }
  }
  if (!parsed.ok()) {
    Fail(parsed.status());
    return;
  }
  if (!parsed->reload_uri.empty()) {
    uri_ = parsed->reload_uri;
  }
  const absl::Duration ttl = std::max(parsed->ttl, config_.min_ttl);
  deps_.listener->OnSteeringManifest(*parsed);
  Schedule(ttl);
}

absl::StatusOr<std::unique_ptr<SteeringClient>> SteeringClient::Create(
    SteeringClientDependencies dependencies, SteeringClientConfig config) {
  if (dependencies.transport == nullptr || dependencies.runner == nullptr ||
      dependencies.parser == nullptr || dependencies.listener == nullptr) {
    return absl::InvalidArgumentError(
        "transport, runner, parser and listener are required");
  }
  if (config.uri.empty()) {
    return absl::InvalidArgumentError("a steering URI is required");
  }
  if (config.min_ttl <= absl::ZeroDuration() ||
      config.failure_retry <= absl::ZeroDuration() ||
      config.max_body_bytes == 0) {
    return absl::InvalidArgumentError(
        "steering timings and body limit must be positive");
  }
  auto impl =
      std::make_shared<Impl>(std::move(dependencies), std::move(config));
  return std::unique_ptr<SteeringClient>(new SteeringClient(std::move(impl)));
}

SteeringClient::SteeringClient(std::shared_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

SteeringClient::~SteeringClient() { impl_->Stop(); }

void SteeringClient::Start() { impl_->Start(); }

void SteeringClient::Stop() { impl_->Stop(); }

uint64_t SteeringClient::PollCount() const { return impl_->PollCount(); }

}
