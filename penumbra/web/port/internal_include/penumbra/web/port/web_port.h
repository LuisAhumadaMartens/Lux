#ifndef PENUMBRA_WEB_PORT_WEB_PORT_H_
#define PENUMBRA_WEB_PORT_WEB_PORT_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/web/mse/fragment_muxer.h"
#include "penumbra/web/mse/media_source_driver.h"
#include "penumbra/web/mse/mse_player.h"
#include "penumbra/web/port/http_byte_stream_provider.h"
#include "penumbra/web/webcodecs/frame_output.h"
#include "penumbra/web/webcodecs/output_path.h"

namespace penumbra::web {

inline constexpr double kNominalProbeFrameRate = 30.0;

struct DecodingProbe {
  std::string track_id;
  StreamType type = StreamType::kVideo;
  std::string mime_type;
  std::string codec;
  int32_t width = 0;
  int32_t height = 0;
  int64_t bitrate = 0;
  double frame_rate = 0.0;
  int32_t channels = 0;
  int32_t sample_rate = 0;

  friend bool operator==(const DecodingProbe&, const DecodingProbe&) = default;
};

class MediaOutput {
 public:
  virtual ~MediaOutput() = default;
  [[nodiscard]] virtual bool IsTypeSupported(
      std::string_view mime_type) const = 0;
  [[nodiscard]] virtual bool SupportsChangeType() const = 0;
  virtual std::unique_ptr<MediaSourceDriver> CreateDriver() = 0;
  [[nodiscard]] virtual OutputPathPreference PreferredOutputPath() const {
    return OutputPathPreference::kAuto;
  }
  [[nodiscard]] virtual bool DeviceRequiresMse() const { return false; }
  virtual void ReportOutputPath(OutputPath path, OutputPathReason reason) {
    static_cast<void>(path);
    static_cast<void>(reason);
  }
  virtual void ProbeDecoding(const DecodingProbe& probe) {
    static_cast<void>(probe);
  }
};

struct WebPortOptions {
  std::shared_ptr<MediaOutput> output;
  std::shared_ptr<FrameOutput> frame_output;
  std::shared_ptr<HttpTransport> transport;
  std::function<absl::Duration()> now;
  std::function<void(LogLevel, std::string_view)> log;
  BufferBudgets buffer_budgets;
  DeviceMemorySignals device_memory;
  MsePlayerOptions mse;
  HttpByteStreamOptions http;
  std::shared_ptr<FragmentMuxerFactory> muxers;
};

[[nodiscard]] absl::StatusOr<std::unique_ptr<Port>> CreateWebPort(
    WebPortOptions options);

absl::Status InjectPlayerErrorForTesting(Player& player, PortError error);

}

#endif
