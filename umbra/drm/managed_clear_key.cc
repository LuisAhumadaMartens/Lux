#include "umbra/drm/managed_clear_key.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/license_exchange.h"
#include "umbra/fetch/backoff.h"

namespace umbra::drm {
namespace {

base::ErrorDetail ManagedError(base::ErrorCode code, std::string reason) {
  return {code,  base::ErrorCategory::kDrm,       base::ErrorSeverity::kFatal,
          false, {{"reason", std::move(reason)}}, nullptr};
}

struct ManagedState {
  std::shared_ptr<ClearKeyBackend> backend;
  std::optional<MediaKeys> keys;
  std::unique_ptr<LicenseExchange> exchange;
  ManagedClearKeyCallbacks callbacks;
  std::mutex mutex;
  std::set<ClearKeyId> requested;
  bool failed = false;
};

void Fail(const std::shared_ptr<ManagedState>& state, base::ErrorDetail error) {
  {
    const std::scoped_lock lock(state->mutex);
    if (state->failed) {
      return;
    }
    state->failed = true;
  }
  if (state->callbacks.failed) {
    state->callbacks.failed(std::move(error));
  }
}

void LicenceApplied(const std::shared_ptr<ManagedState>& owner,
                    const ClearKeyId& key_id, const MediaKeySession& session,
                    OperationResult result) {
  if (!result.Succeeded()) {
    Fail(owner, result.error.has_value()
                    ? *std::move(result.error)
                    : ManagedError(base::ErrorCode::kDrmLicenseRequestFailed,
                                   "the ClearKey licence was not applied"));
    return;
  }
  if (owner->callbacks.session_updated) {
    owner->callbacks.session_updated(session.GetSessionId(),
                                     session.GetKeyStatuses());
  }
  if (!owner->backend->HasKey(key_id)) {
    Fail(owner, ManagedError(base::ErrorCode::kDrmLicenseResponseInvalid,
                             "the ClearKey licence lacks the requested key"));
    return;
  }
  if (owner->callbacks.keys_changed) {
    owner->callbacks.keys_changed();
  }
}

void Request(const std::shared_ptr<ManagedState>& state,
             const ClearKeyId& key_id) {
  if (!state->keys.has_value()) {
    Fail(state, ManagedError(base::ErrorCode::kDrmBackendOperationFailed,
                             "the ClearKey media keys were not created"));
    return;
  }
  SessionCreateResult created =
      state->keys->CreateSession(SessionType::kTemporary);
  if (!created.session.has_value()) {
    Fail(state, created.error.has_value()
                    ? *std::move(created.error)
                    : ManagedError(base::ErrorCode::kDrmBackendOperationFailed,
                                   "the ClearKey session was not created"));
    return;
  }
  MediaKeySession session = *std::move(created.session);
  const std::weak_ptr<ManagedState> weak = state;
  session.SetKeyStatusesHandler(
      [weak, session_id = session.GetSessionId()](
          const std::vector<KeyInformation>& statuses) {
        const std::shared_ptr<ManagedState> owner = weak.lock();
        if (owner != nullptr && owner->callbacks.key_statuses_changed) {
          owner->callbacks.key_statuses_changed(session_id, statuses);
        }
      });
  state->exchange->Attach(
      session, [weak, key_id, session](OperationResult result) {
        const std::shared_ptr<ManagedState> owner = weak.lock();
        if (owner != nullptr) {
          LicenceApplied(owner, key_id, session, std::move(result));
        }
      });
  const std::array<ClearKeyId, 1> ids{key_id};
  const std::string init_data = ClearKeyLicenseRequest(ids);
  session.GenerateRequest(
      InitDataType::kKeyIds,
      std::vector<uint8_t>(init_data.begin(), init_data.end()),
      [weak](OperationResult result) {
        const std::shared_ptr<ManagedState> owner = weak.lock();
        if (owner != nullptr && !result.Succeeded()) {
          Fail(owner,
               result.error.has_value()
                   ? *std::move(result.error)
                   : ManagedError(base::ErrorCode::kDrmBackendOperationFailed,
                                  "the ClearKey request was not generated"));
        }
      });
}

}

ManagedClearKeyDecryptor MakeManagedClearKeyDecryptor(
    std::shared_ptr<penumbra::CryptoProvider> crypto,
    std::shared_ptr<penumbra::HttpTransport> transport,
    std::shared_ptr<base::SequencedTaskRunner> runner,
    LicenseExchangeConfig config, std::shared_ptr<fetch::JitterSource> jitter,
    ManagedClearKeyCallbacks callbacks) {
  auto state = std::make_shared<ManagedState>();
  state->backend = std::make_shared<ClearKeyBackend>(std::move(crypto));
  state->callbacks = std::move(callbacks);
  AccessResult access =
      KeySystemAccess::Request(std::string(kClearKeySystem),
                               {.init_data_types = {InitDataType::kKeyIds},
                                .session_types = {SessionType::kTemporary},
                                .content_types = {}},
                               state->backend);
  if (access.access.has_value()) {
    state->keys = access.access->CreateMediaKeys();
  }
  state->exchange =
      std::make_unique<LicenseExchange>(std::move(transport), std::move(runner),
                                        std::move(config), std::move(jitter));
  const std::optional<base::ErrorDetail> setup_error =
      access.Succeeded() ? std::nullopt : std::move(access.error);
  ManagedClearKeyDecryptor result;
  result.decrypt = [state](penumbra::EncodedSample& sample) {
    return DecryptEncodedSample(*state->backend, sample);
  };
  result.ready = [state, setup_error](const penumbra::EncodedSample& sample) {
    if (!sample.encryption.has_value()) {
      return true;
    }
    const ClearKeyId& key_id = sample.encryption->key_id;
    if (state->backend->HasKey(key_id)) {
      return true;
    }
    if (setup_error.has_value()) {
      Fail(state, *setup_error);
      return false;
    }
    bool too_many = false;
    {
      const std::scoped_lock lock(state->mutex);
      if (state->failed || state->requested.contains(key_id)) {
        return false;
      }
      too_many = state->requested.size() >= kMaxClearKeyIds;
      if (!too_many) {
        state->requested.insert(key_id);
      }
    }
    if (too_many) {
      Fail(state, ManagedError(base::ErrorCode::kDrmConfigurationUnsupported,
                               "the stream names too many ClearKey key IDs"));
      return false;
    }
    Request(state, key_id);
    return false;
  };
  return result;
}

}
