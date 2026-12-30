#ifndef UMBRA_PIPELINE_FALLBACK_SOURCE_H_
#define UMBRA_PIPELINE_FALLBACK_SOURCE_H_

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/player.h"
#include "umbra/base/task_runner.h"
#include "umbra/pipeline/open_rejection.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/source/buffered_reader.h"
#include "umbra/source/data_source.h"

namespace umbra::pipeline {

class FallbackSlot {
 public:
  FallbackSlot() = default;
  FallbackSlot(const FallbackSlot&) = delete;
  FallbackSlot& operator=(const FallbackSlot&) = delete;
  virtual ~FallbackSlot() = default;

  [[nodiscard]] virtual bool Accepts(std::span<const uint8_t> window,
                                     std::string_view name_hint) const = 0;
  [[nodiscard]] virtual std::unique_ptr<SampleSource> CreateSource(
      std::shared_ptr<source::DataSource> data_source,
      std::shared_ptr<source::BufferedReader> reader, std::string name_hint,
      OpenRejectionHandler on_rejected) = 0;
};

[[nodiscard]] std::shared_ptr<FallbackSlot> CreateFallbackSlot(
    const std::shared_ptr<penumbra::FallbackDemuxerProvider>& provider,
    const std::shared_ptr<base::SequencedTaskRunner>& runner,
    const std::shared_ptr<const penumbra::CapabilityProvider>& capabilities =
        nullptr);

}

#endif
