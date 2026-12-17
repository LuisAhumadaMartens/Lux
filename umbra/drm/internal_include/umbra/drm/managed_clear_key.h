#ifndef UMBRA_DRM_MANAGED_CLEAR_KEY_H_
#define UMBRA_DRM_MANAGED_CLEAR_KEY_H_

#include <functional>
#include <memory>

#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/license_exchange.h"
#include "umbra/fetch/backoff.h"

namespace umbra::drm {

struct ManagedClearKeyCallbacks {
  std::function<void()> keys_changed;
  std::function<void(base::ErrorDetail)> failed;
};

using SampleKeyGate = std::function<bool(const penumbra::EncodedSample&)>;

struct ManagedClearKeyDecryptor {
  EncodedSampleDecryptor decrypt;
  SampleKeyGate ready;
};

[[nodiscard]] ManagedClearKeyDecryptor MakeManagedClearKeyDecryptor(
    std::shared_ptr<penumbra::CryptoProvider> crypto,
    std::shared_ptr<penumbra::HttpTransport> transport,
    std::shared_ptr<base::SequencedTaskRunner> runner,
    LicenseExchangeConfig config, std::shared_ptr<fetch::JitterSource> jitter,
    ManagedClearKeyCallbacks callbacks);

}

#endif
