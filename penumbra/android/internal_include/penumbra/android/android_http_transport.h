#ifndef PENUMBRA_ANDROID_ANDROID_HTTP_TRANSPORT_H_
#define PENUMBRA_ANDROID_ANDROID_HTTP_TRANSPORT_H_

#include <memory>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/http_stack.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::android {

HttpProtocol ProtocolFromName(std::string_view name);

class AndroidHttpTransport final : public HttpTransport {
 public:
  class Core;

  static absl::StatusOr<std::shared_ptr<AndroidHttpTransport>> Create(
      std::shared_ptr<HttpStack> stack);

  AndroidHttpTransport(const AndroidHttpTransport&) = delete;
  AndroidHttpTransport& operator=(const AndroidHttpTransport&) = delete;
  ~AndroidHttpTransport() override;

  absl::StatusOr<std::unique_ptr<HttpRequestHandle>> Start(
      HttpRequest request,
      std::shared_ptr<HttpTransportCallbacks> callbacks) override;
  absl::Status Stop() override;

 private:
  explicit AndroidHttpTransport(std::shared_ptr<Core> core);

  std::shared_ptr<Core> core_;
};

}

#endif
