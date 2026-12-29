#include "http_fixture_server.h"

#import <Foundation/Foundation.h>
#import <Network/Network.h>
#import <Security/Security.h>
#include <TargetConditionals.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::apple::test {
namespace {

constexpr size_t kMaximumHeadBytes = size_t{64} * 1024U;
constexpr std::string_view kHeadEnd = "\r\n\r\n";
constexpr std::chrono::seconds kListenLimit{10};

struct SendOutcome {
  bool finished = false;
  bool sent = false;
};

std::optional<FixtureRequest> ParseRequest(std::string_view head) {
  const std::vector<std::string_view> lines = absl::StrSplit(head, "\r\n");
  const std::vector<std::string_view> start = absl::StrSplit(lines.front(), ' ');
  if (start.size() != 3) {
    return std::nullopt;
  }
  FixtureRequest request;
  request.method = std::string(start[0]);
  request.target = std::string(start[1]);
  request.received = std::chrono::steady_clock::now();
  for (size_t index = 1; index < lines.size(); ++index) {
    const size_t colon = lines[index].find(':');
    if (colon == std::string_view::npos) {
      return std::nullopt;
    }
    request.headers.push_back(
        {.name = absl::AsciiStrToLower(lines[index].substr(0, colon)),
         .value = std::string(absl::StripAsciiWhitespace(lines[index].substr(colon + 1)))});
  }
  return request;
}

absl::StatusOr<sec_identity_t> LoadIdentity(const FixtureTls& tls) {
#if TARGET_OS_OSX
  static_cast<void>(tls);
  return absl::UnimplementedError("the TLS fixture imports its identity on simulators only");
#else
  NSString* const path = [NSString stringWithUTF8String:tls.pkcs12_path.c_str()];
  NSData* const data = path == nil ? nil : [NSData dataWithContentsOfFile:path];
  NSString* const passphrase = [NSString stringWithUTF8String:tls.passphrase.c_str()];
  if (data == nil || passphrase == nil) {
    return absl::NotFoundError(absl::StrCat("TLS fixture identity is missing: ", tls.pkcs12_path));
  }
  NSDictionary* const options = @{(__bridge id)kSecImportExportPassphrase : passphrase};
  CFArrayRef items = nullptr;
  const OSStatus status =
      SecPKCS12Import((__bridge CFDataRef)data, (__bridge CFDictionaryRef)options, &items);
  NSArray* const imported = CFBridgingRelease(items);
  if (status != errSecSuccess) {
    return absl::InvalidArgumentError(
        absl::StrCat("TLS fixture identity import failed (", status, ")"));
  }
  NSDictionary* const first = imported.firstObject;
  id const identity = first[(__bridge id)kSecImportItemIdentity];
  if (identity == nil) {
    return absl::InvalidArgumentError("TLS fixture bundle holds no usable identity");
  }
  sec_identity_t const result = sec_identity_create((__bridge SecIdentityRef)identity);
  if (result == nil) {
    return absl::InternalError("TLS fixture identity is unusable");
  }
  return result;
#endif
}

class Connection final : public FixtureConnection, public std::enable_shared_from_this<Connection> {
 public:
  explicit Connection(nw_connection_t connection) : connection_(connection) {}

  void Start(dispatch_queue_t queue) {
    const std::weak_ptr<Connection> weak = weak_from_this();
    nw_connection_set_queue(connection_, queue);
    nw_connection_set_state_changed_handler(
        connection_, ^(nw_connection_state_t state, nw_error_t error) {
          static_cast<void>(error);
          if (state != nw_connection_state_failed && state != nw_connection_state_cancelled) {
            return;
          }
          if (const std::shared_ptr<Connection> self = weak.lock()) {
            self->MarkClosed();
          }
        });
    nw_connection_start(connection_);
    Receive();
  }

  std::optional<std::string> ReadHead() {
    std::unique_lock lock(mutex_);
    condition_.wait(lock, [this] {
      return closed_ || inbox_.find(kHeadEnd) != std::string::npos ||
             inbox_.size() > kMaximumHeadBytes;
    });
    const size_t end = inbox_.find(kHeadEnd);
    if (end == std::string::npos) {
      return std::nullopt;
    }
    return inbox_.substr(0, end);
  }

  bool Send(std::string_view bytes) override {
    if (bytes.empty()) {
      const std::scoped_lock lock(mutex_);
      return !closed_;
    }
    const auto outcome = std::make_shared<SendOutcome>();
    const std::shared_ptr<Connection> self = shared_from_this();
    dispatch_data_t const data =
        dispatch_data_create(bytes.data(), bytes.size(), nil, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    nw_connection_send(connection_, data, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, false,
                       ^(nw_error_t error) {
                         {
                           const std::scoped_lock lock(self->mutex_);
                           outcome->finished = true;
                           outcome->sent = error == nil;
                         }
                         self->condition_.notify_all();
                       });
    std::unique_lock lock(mutex_);
    condition_.wait(lock, [this, &outcome] { return outcome->finished || closed_; });
    return outcome->finished && outcome->sent;
  }

  bool WaitUntilClosed(std::chrono::milliseconds limit) override {
    std::unique_lock lock(mutex_);
    return condition_.wait_for(lock, limit, [this] { return closed_; });
  }

  void Finish() {
    const std::shared_ptr<Connection> self = shared_from_this();
    nw_connection_send(connection_, nil, NW_CONNECTION_FINAL_MESSAGE_CONTEXT, true,
                       ^(nw_error_t error) {
                         static_cast<void>(error);
                         nw_connection_cancel(self->connection_);
                       });
  }

  void Abort() {
    nw_connection_force_cancel(connection_);
    MarkClosed();
  }

 private:
  void Receive() {
    const std::shared_ptr<Connection> self = shared_from_this();
    nw_connection_receive(
        connection_, 1, static_cast<uint32_t>(kMaximumHeadBytes),
        ^(dispatch_data_t content, nw_content_context_t context, bool complete, nw_error_t error) {
          const bool ended =
              error != nil ||
              (complete && (context == nil || nw_content_context_get_is_final(context)));
          self->Received(content, ended);
        });
  }

  void Received(dispatch_data_t content, bool ended) {
    {
      const std::scoped_lock lock(mutex_);
      if (content != nil && inbox_.size() <= kMaximumHeadBytes) {
        std::string* const inbox = &inbox_;
        dispatch_data_apply(
            content, ^bool(dispatch_data_t region, size_t offset, const void* buffer, size_t size) {
              static_cast<void>(region);
              static_cast<void>(offset);
              inbox->append(static_cast<const char*>(buffer), size);
              return true;
            });
      }
      closed_ = closed_ || ended;
    }
    condition_.notify_all();
    if (!ended) {
      Receive();
    }
  }

  void MarkClosed() {
    {
      const std::scoped_lock lock(mutex_);
      closed_ = true;
    }
    condition_.notify_all();
  }

  const nw_connection_t connection_;
  std::mutex mutex_;
  std::condition_variable condition_;
  std::string inbox_;
  bool closed_ = false;
};

}

std::string_view FixtureRequest::Header(std::string_view name) const {
  for (const HttpHeader& header : headers) {
    if (absl::EqualsIgnoreCase(header.name, name)) {
      return header.value;
    }
  }
  return {};
}

std::string FixtureHead(int status, const std::vector<HttpHeader>& headers, size_t content_length) {
  std::string head =
      absl::StrCat("HTTP/1.1 ", status, " Fixture\r\nContent-Length: ", content_length,
                   "\r\nConnection: close\r\n");
  for (const HttpHeader& header : headers) {
    absl::StrAppend(&head, header.name, ": ", header.value, "\r\n");
  }
  absl::StrAppend(&head, "\r\n");
  return head;
}

std::string FixtureResponse(int status, const std::vector<HttpHeader>& headers,
                            std::string_view body) {
  return absl::StrCat(FixtureHead(status, headers, body.size()), body);
}

class HttpFixtureServer::Core final : public std::enable_shared_from_this<Core> {
 public:
  Core(Handler handler, bool secure) : handler_(std::move(handler)), secure_(secure) {}
  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;
  ~Core() { Stop(); }

  absl::Status Listen(nw_parameters_t parameters) {
    listener_ = nw_listener_create(parameters);
    if (listener_ == nil) {
      return absl::InternalError("the fixture listener could not be created");
    }
    queue_ = dispatch_queue_create("com.lux.http-fixture-server", DISPATCH_QUEUE_SERIAL);
    const std::weak_ptr<Core> weak = weak_from_this();
    nw_listener_set_queue(listener_, queue_);
    nw_listener_set_state_changed_handler(listener_,
                                          ^(nw_listener_state_t state, nw_error_t error) {
                                            static_cast<void>(error);
                                            if (const std::shared_ptr<Core> self = weak.lock()) {
                                              self->ListenerChanged(state);
                                            }
                                          });
    nw_listener_set_new_connection_handler(listener_, ^(nw_connection_t connection) {
      const std::shared_ptr<Core> self = weak.lock();
      if (self == nullptr || !self->Accept(connection)) {
        nw_connection_cancel(connection);
      }
    });
    nw_listener_start(listener_);
    std::unique_lock lock(mutex_);
    if (!condition_.wait_for(lock, kListenLimit, [this] { return ready_ || failed_; }) || failed_) {
      return absl::UnavailableError("the fixture listener did not start");
    }
    port_ = nw_listener_get_port(listener_);
    return absl::OkStatus();
  }

  void Stop() {
    {
      const std::scoped_lock lock(mutex_);
      if (stopped_) {
        return;
      }
      stopped_ = true;
      for (const std::shared_ptr<Connection>& connection : live_) {
        connection->Abort();
      }
    }
    if (listener_ != nil) {
      nw_listener_cancel(listener_);
    }
    for (std::thread& worker : workers_) {
      worker.join();
    }
  }

  [[nodiscard]] std::string BaseUrl() const {
    return absl::StrCat(secure_ ? "https" : "http", "://127.0.0.1:", port_);
  }

  [[nodiscard]] std::vector<FixtureRequest> Requests() const {
    const std::scoped_lock lock(mutex_);
    return requests_;
  }

  [[nodiscard]] size_t Connections() const {
    const std::scoped_lock lock(mutex_);
    return live_.size();
  }

 private:
  void ListenerChanged(nw_listener_state_t state) {
    {
      const std::scoped_lock lock(mutex_);
      ready_ = ready_ || state == nw_listener_state_ready;
      failed_ = failed_ || state == nw_listener_state_failed;
    }
    condition_.notify_all();
  }

  bool Accept(nw_connection_t connection) {
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      return false;
    }
    auto accepted = std::make_shared<Connection>(connection);
    accepted->Start(queue_);
    live_.push_back(accepted);
    workers_.emplace_back([this, accepted] { Serve(accepted); });
    return true;
  }

  void Serve(const std::shared_ptr<Connection>& connection) {
    const std::optional<std::string> head = connection->ReadHead();
    const std::optional<FixtureRequest> request =
        head.has_value() ? ParseRequest(*head) : std::nullopt;
    if (!request.has_value()) {
      connection->Abort();
      return;
    }
    {
      const std::scoped_lock lock(mutex_);
      requests_.push_back(*request);
    }
    handler_(*connection, *request);
    connection->Finish();
  }

  const Handler handler_;
  const bool secure_;
  nw_listener_t listener_ = nil;
  dispatch_queue_t queue_ = nil;
  int port_ = 0;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  bool ready_ = false;
  bool failed_ = false;
  bool stopped_ = false;
  std::vector<FixtureRequest> requests_;
  std::vector<std::shared_ptr<Connection>> live_;
  std::vector<std::thread> workers_;
};

absl::StatusOr<std::unique_ptr<HttpFixtureServer>> HttpFixtureServer::Start(
    Handler handler, std::optional<FixtureTls> tls) {
  if (!handler) {
    return absl::InvalidArgumentError("the fixture server needs a handler");
  }
  nw_parameters_configure_protocol_block_t secure = NW_PARAMETERS_DISABLE_PROTOCOL;
  if (tls.has_value()) {
    absl::StatusOr<sec_identity_t> identity = LoadIdentity(*tls);
    if (!identity.ok()) {
      return identity.status();
    }
    sec_identity_t const local = *identity;
    secure = ^(nw_protocol_options_t options) {
      sec_protocol_options_t const security = nw_tls_copy_sec_protocol_options(options);
      sec_protocol_options_set_local_identity(security, local);
    };
  }
  nw_parameters_t const parameters =
      nw_parameters_create_secure_tcp(secure, NW_PARAMETERS_DEFAULT_CONFIGURATION);
  nw_parameters_set_local_endpoint(parameters, nw_endpoint_create_host("127.0.0.1", "0"));
  auto core = std::make_shared<Core>(std::move(handler), tls.has_value());
  if (absl::Status status = core->Listen(parameters); !status.ok()) {
    return status;
  }
  return std::unique_ptr<HttpFixtureServer>(new HttpFixtureServer(std::move(core)));
}

HttpFixtureServer::HttpFixtureServer(std::shared_ptr<Core> core) : core_(std::move(core)) {}

HttpFixtureServer::~HttpFixtureServer() { Stop(); }

void HttpFixtureServer::Stop() { core_->Stop(); }

std::string HttpFixtureServer::BaseUrl() const { return core_->BaseUrl(); }

std::vector<FixtureRequest> HttpFixtureServer::Requests() const { return core_->Requests(); }

size_t HttpFixtureServer::Connections() const { return core_->Connections(); }

}
