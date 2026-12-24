#ifndef PENUMBRA_ANDROID_HTTP_STACK_H_
#define PENUMBRA_ANDROID_HTTP_STACK_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"

namespace penumbra::android {

struct StackRequest {
  HttpMethod method = HttpMethod::kGet;
  std::string url;
  std::vector<HttpHeader> headers;
  SharedBytes body;
  RequestPriority priority = RequestPriority::kNormal;
  absl::Duration connect_timeout = absl::Seconds(10);
  bool paused = false;
};

struct StackResponse {
  int status = 0;
  std::vector<HttpHeader> headers;
  HttpProtocol protocol = HttpProtocol::kUnknown;
  std::string redirect_url;
};

enum class StackFailure { kOther, kTimeout, kTls };

class StackExchangeEvents {
 public:
  virtual ~StackExchangeEvents() = default;
  virtual void OnResponse(StackResponse response) = 0;
  virtual void OnData(SharedBytes data) = 0;
  virtual void OnFinished() = 0;
  virtual void OnFailed(StackFailure failure, std::string_view detail) = 0;
};

class StackExchange {
 public:
  virtual ~StackExchange() = default;
  virtual void Cancel() = 0;
  virtual void Pause() = 0;
  virtual void Resume() = 0;
};

class HttpStack {
 public:
  virtual ~HttpStack() = default;
  virtual bool CleartextPermitted(std::string_view host) = 0;
  virtual absl::StatusOr<std::unique_ptr<StackExchange>> Open(
      StackRequest request, std::shared_ptr<StackExchangeEvents> events) = 0;
};

}

#endif
