#ifndef PENUMBRA_APPLE_LOOPBACK_HTTP_SERVER_H_
#define PENUMBRA_APPLE_LOOPBACK_HTTP_SERVER_H_

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "absl/status/statusor.h"

namespace penumbra::apple::test {

class LoopbackHttpServer {
 public:
  using Handler = std::function<std::string(std::string_view request_head)>;

  static absl::StatusOr<std::unique_ptr<LoopbackHttpServer>> Start(
      Handler handler);

  LoopbackHttpServer(const LoopbackHttpServer&) = delete;
  LoopbackHttpServer& operator=(const LoopbackHttpServer&) = delete;
  ~LoopbackHttpServer();

  void Stop();

  [[nodiscard]] std::string Url(std::string_view path) const;

 private:
  LoopbackHttpServer(int socket, std::array<int, 2> wake, int port,
                     Handler handler);

  void Accept();
  void Serve(int connection) const;

  const int socket_;
  const std::array<int, 2> wake_;
  const int port_;
  const Handler handler_;
  std::mutex mutex_;
  bool stopped_ = false;
  std::vector<int> connections_;
  std::vector<std::thread> workers_;
  std::thread acceptor_;
};

}

#endif
