#ifndef PENUMBRA_INTERFACE_PORT_H_
#define PENUMBRA_INTERFACE_PORT_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "penumbra/interface/components.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/log_sink.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/interface/subtitle_charset.h"
#include "penumbra/interface/system_fonts.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player.h"

namespace penumbra {

struct DeviceMemorySignals {
  bool low_ram_device = false;
  std::optional<std::uint64_t> total_memory_bytes;
  std::optional<double> device_memory_gib;

  friend bool operator==(const DeviceMemorySignals&,
                         const DeviceMemorySignals&) = default;
};

class MemoryPressureObserver {
 public:
  virtual ~MemoryPressureObserver() = default;
  virtual absl::Status OnMemoryPressure(MemoryPressure pressure) = 0;
};

class CaptionPreferencesObserver {
 public:
  virtual ~CaptionPreferencesObserver() = default;
  virtual void OnCaptionPreferencesChanged(
      const CaptionPreferences& preferences) = 0;
};

class CaptionPreferenceProvider {
 public:
  virtual ~CaptionPreferenceProvider() = default;
  [[nodiscard]] virtual absl::StatusOr<CaptionPreferences>
  GetCaptionPreferences() const = 0;
  virtual absl::Status SetCaptionPreferencesObserver(
      std::shared_ptr<CaptionPreferencesObserver> observer) = 0;
};

class AudioPreferenceProvider {
 public:
  virtual ~AudioPreferenceProvider() = default;
  [[nodiscard]] virtual absl::StatusOr<AudioPreferences> GetAudioPreferences()
      const {
    return AudioPreferences{};
  }
};

class Port : public PlayerFactory,
             public CapabilityProvider,
             public ComponentFactory,
             public TaskRunnerProvider,
             public HttpTransportProvider,
             public StreamProviderCatalogue,
             public FallbackDemuxerProvider,
             public LogSink,
             public CaptionPreferenceProvider,
             public AudioPreferenceProvider,
             public UrlPlayerProvider {
 public:
  [[nodiscard]] Port* AsPort() final { return this; }
  [[nodiscard]] UrlPlayerProvider* AsUrlPlayerProvider() final { return this; }
  [[nodiscard]] virtual std::shared_ptr<CryptoProvider> GetCryptoProvider() {
    return nullptr;
  }
  [[nodiscard]] virtual BufferBudgets GetBufferBudgets() const = 0;
  virtual absl::Status SetControlTaskRunner(
      const std::shared_ptr<ControlTaskRunner>& runner) {
    static_cast<void>(runner);
    return absl::UnimplementedError(
        "the port cannot use an embedder control task runner");
  }
  virtual absl::Status SetMemoryPressureObserver(
      std::shared_ptr<MemoryPressureObserver> observer) = 0;
  [[nodiscard]] virtual DeviceMemorySignals GetDeviceMemorySignals() const {
    return {};
  }
  [[nodiscard]] virtual std::shared_ptr<const SubtitleCharsetConverter>
  GetSubtitleCharsetConverter() const {
    return nullptr;
  }
  virtual absl::Status SetVideoOutput(void* native_window) {
    static_cast<void>(native_window);
    return absl::UnimplementedError("the port does not take a video output");
  }
  [[nodiscard]] virtual std::shared_ptr<const SystemFontProvider>
  GetSystemFontProvider() const {
    return nullptr;
  }
};

}

#endif
