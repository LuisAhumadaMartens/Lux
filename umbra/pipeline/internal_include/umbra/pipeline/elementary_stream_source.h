#ifndef UMBRA_PIPELINE_ELEMENTARY_STREAM_SOURCE_H_
#define UMBRA_PIPELINE_ELEMENTARY_STREAM_SOURCE_H_

#include <cstddef>
#include <cstdint>
#include <memory>

#include "absl/status/statusor.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/url_redactor.h"
#include "umbra/pipeline/sample_source.h"

namespace umbra::pipeline {

inline constexpr size_t kDefaultElementaryPauseThresholdBytes =
    size_t{8} * 1024 * 1024;

struct ElementaryStreamSourceOptions {
  size_t pause_threshold_bytes = kDefaultElementaryPauseThresholdBytes;
  std::shared_ptr<const penumbra::CapabilityProvider> capabilities = nullptr;
};

class ElementaryStreamSource final : public SampleSource {
 public:
  static absl::StatusOr<std::unique_ptr<ElementaryStreamSource>> Create(
      std::shared_ptr<penumbra::ElementaryStreamProvider> provider,
      penumbra::ElementaryStreamRequest request,
      std::shared_ptr<base::SequencedTaskRunner> runner,
      std::shared_ptr<const base::UrlRedactor> redactor,
      ElementaryStreamSourceOptions options = {});

  ~ElementaryStreamSource() override;
  ElementaryStreamSource(const ElementaryStreamSource&) = delete;
  ElementaryStreamSource& operator=(const ElementaryStreamSource&) = delete;

  void Open(std::shared_ptr<SampleSink> sink) override;
  void RequestSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                      size_t max_samples) override;
  [[nodiscard]] SeekPoint ResolveSeek(penumbra::MediaTime position,
                                      SeekMode mode,
                                      FastSeekSnap snap) const override;
  void Seek(penumbra::SeekTicket ticket,
            penumbra::MediaTime decode_position) override;
  void Close() override;

 private:
  class Impl;
  explicit ElementaryStreamSource(std::shared_ptr<Impl> impl);

  std::shared_ptr<Impl> impl_;
};

}

#endif
