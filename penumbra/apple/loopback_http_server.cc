#include "loopback_http_server.h"

#include <netinet/in.h>
#include <sys/_endian.h>
#include <sys/_types/_socklen_t.h>
#include <sys/_types/_ssize_t.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"

namespace penumbra::apple::test {
namespace {

constexpr size_t kMaximumHeadBytes = size_t{64} * 1024U;

}

absl::StatusOr<std::unique_ptr<LoopbackHttpServer>> LoopbackHttpServer::Start(
    Handler handler) {
  const int socket = ::socket(AF_INET, SOCK_STREAM, 0);
  if (socket < 0) {
    return absl::ErrnoToStatus(errno, "socket");
  }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t length = sizeof(address);
  auto* const generic = reinterpret_cast<sockaddr*>(&address);
  if (::bind(socket, generic, length) != 0 || ::listen(socket, 16) != 0 ||
      ::getsockname(socket, generic, &length) != 0) {
    absl::Status status = absl::ErrnoToStatus(errno, "listen");
    ::close(socket);
    return status;
  }
  std::array<int, 2> wake{};
  if (::pipe(wake.data()) != 0) {
    absl::Status status = absl::ErrnoToStatus(errno, "pipe");
    ::close(socket);
    return status;
  }
  return std::unique_ptr<LoopbackHttpServer>(new LoopbackHttpServer(
      socket, wake, ntohs(address.sin_port), std::move(handler)));
}

LoopbackHttpServer::LoopbackHttpServer(int socket, std::array<int, 2> wake,
                                       int port, Handler handler)
    : socket_(socket),
      wake_(wake),
      port_(port),
      handler_(std::move(handler)),
      acceptor_([this] { Accept(); }) {}

LoopbackHttpServer::~LoopbackHttpServer() { Stop(); }

void LoopbackHttpServer::Stop() {
  {
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      return;
    }
    stopped_ = true;
    for (const int connection : connections_) {
      ::shutdown(connection, SHUT_RDWR);
    }
  }
  ::close(wake_[1]);
  acceptor_.join();
  ::close(wake_[0]);
  ::close(socket_);
  for (std::thread& worker : workers_) {
    worker.join();
  }
  for (const int connection : connections_) {
    ::close(connection);
  }
}

std::string LoopbackHttpServer::Url(std::string_view path) const {
  return absl::StrCat("http://127.0.0.1:", port_, path);
}

void LoopbackHttpServer::Accept() {
  std::array<pollfd, 2> waits{
      {{.fd = socket_, .events = POLLIN, .revents = 0},
       {.fd = wake_[0], .events = POLLIN, .revents = 0}}};
  while (true) {
    if (::poll(waits.data(), waits.size(), -1) < 0) {
      if (errno == EINTR) {
        continue;
      }
      return;
    }
    if (waits[1].revents != 0) {
      return;
    }
    const int connection = ::accept(socket_, nullptr, nullptr);
    if (connection < 0) {
      return;
    }
    const std::scoped_lock lock(mutex_);
    if (stopped_) {
      ::close(connection);
      return;
    }
    const int enabled = 1;
    ::setsockopt(connection, SOL_SOCKET, SO_NOSIGPIPE, &enabled,
                 sizeof(enabled));
    connections_.push_back(connection);
    workers_.emplace_back([this, connection] { Serve(connection); });
  }
}

void LoopbackHttpServer::Serve(int connection) const {
  std::string head;
  std::array<char, 4096> buffer{};
  while (head.find("\r\n\r\n") == std::string::npos) {
    const ssize_t read = ::recv(connection, buffer.data(), buffer.size(), 0);
    if (read <= 0 || head.size() > kMaximumHeadBytes) {
      return;
    }
    head.append(buffer.data(), static_cast<size_t>(read));
  }
  const std::string response = handler_(head);
  std::string_view pending = response;
  while (!pending.empty()) {
    const ssize_t sent = ::send(connection, pending.data(), pending.size(), 0);
    if (sent <= 0) {
      return;
    }
    pending.remove_prefix(static_cast<size_t>(sent));
  }
  ::shutdown(connection, SHUT_WR);
}

}
