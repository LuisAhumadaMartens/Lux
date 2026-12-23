#ifndef PENUMBRA_ANDROID_VIDEO_DECODER_H_
#define PENUMBRA_ANDROID_VIDEO_DECODER_H_

#include <cstddef>
#include <memory>
#include <span>
#include <string>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/video_output.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {

class AndroidVideoDecoder final : public Decoder {
 public:
  static constexpr size_t kGrantSamples = 4;

  static absl::StatusOr<std::unique_ptr<Decoder>> Create(
      std::shared_ptr<AndroidVideoOutput> output, std::string decoder_name,
      const StreamConfig& config, SeekTicket ticket,
      std::shared_ptr<DecoderCallbacks> callbacks);

  AndroidVideoDecoder(const AndroidVideoDecoder&) = delete;
  AndroidVideoDecoder& operator=(const AndroidVideoDecoder&) = delete;
  ~AndroidVideoDecoder() override;

  absl::Status WriteSamples(SeekTicket ticket,
                            std::span<const EncodedSample> samples) override;
  absl::Status EndOfStream(SeekTicket ticket) override;
  absl::Status Flush(SeekTicket ticket) override;
  absl::Status Stop() override;

 private:
  class Core;

  explicit AndroidVideoDecoder(std::shared_ptr<Core> core);

  std::shared_ptr<Core> core_;
};

}

#endif
