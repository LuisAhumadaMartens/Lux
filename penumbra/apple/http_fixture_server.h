#ifndef PENUMBRA_APPLE_HTTP_FIXTURE_SERVER_H_
#define PENUMBRA_APPLE_HTTP_FIXTURE_SERVER_H_

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::apple::test {

struct FixtureRequest {
  std::string method;
  std::string target;
  std::vector<HttpHeader> headers;
  std::chrono::steady_clock::time_point received;

  [[nodiscard]] std::string_view Header(std::string_view name) const;
};

class FixtureConnection {
 public:
  FixtureConnection() = default;
  FixtureConnection(const FixtureConnection&) = delete;
  FixtureConnection& operator=(const FixtureConnection&) = delete;
  virtual ~FixtureConnection() = default;

  virtual bool Send(std::string_view bytes) = 0;
  virtual bool WaitUntilClosed(std::chrono::milliseconds limit) = 0;
};

struct FixtureTls {
  std::string pkcs12_path;
  std::string passphrase;
};

[[nodiscard]] std::string FixtureHead(int status,
                                      const std::vector<HttpHeader>& headers,
                                      size_t content_length);

[[nodiscard]] std::string FixtureResponse(
    int status, const std::vector<HttpHeader>& headers, std::string_view body);

class HttpFixtureServer {
 public:
  using Handler =
      std::function<void(FixtureConnection&, const FixtureRequest&)>;

  static absl::StatusOr<std::unique_ptr<HttpFixtureServer>> Start(
      Handler handler, std::optional<FixtureTls> tls = std::nullopt);

  HttpFixtureServer(const HttpFixtureServer&) = delete;
  HttpFixtureServer& operator=(const HttpFixtureServer&) = delete;
  ~HttpFixtureServer();

  void Stop();

  [[nodiscard]] std::string BaseUrl() const;
  [[nodiscard]] std::vector<FixtureRequest> Requests() const;
  [[nodiscard]] size_t Connections() const;

 private:
  class Core;

  explicit HttpFixtureServer(std::shared_ptr<Core> core);

  std::shared_ptr<Core> core_;
};

}

#endif
