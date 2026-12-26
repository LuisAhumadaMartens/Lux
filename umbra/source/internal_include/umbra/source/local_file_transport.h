#ifndef UMBRA_SOURCE_LOCAL_FILE_TRANSPORT_H_
#define UMBRA_SOURCE_LOCAL_FILE_TRANSPORT_H_

#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"

namespace umbra::source {

class LocalFileTransport final : public penumbra::HttpTransport {
 public:
  LocalFileTransport(std::shared_ptr<penumbra::ByteStreamProvider> files,
                     std::shared_ptr<penumbra::HttpTransport> network,
                     std::shared_ptr<base::SequencedTaskRunner> runner);

  void SetTlsPostQuantumMode(penumbra::TlsPostQuantumMode mode) override;
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override;
  absl::Status Stop() override;

 private:
  std::shared_ptr<penumbra::ByteStreamProvider> files_;
  std::shared_ptr<penumbra::HttpTransport> network_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
};

}

#endif
