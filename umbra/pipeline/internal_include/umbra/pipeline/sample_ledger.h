#ifndef UMBRA_PIPELINE_SAMPLE_LEDGER_H_
#define UMBRA_PIPELINE_SAMPLE_LEDGER_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"

namespace umbra::pipeline {

class SampleLedger : public std::enable_shared_from_this<SampleLedger> {
 public:
  [[nodiscard]] penumbra::SharedBytes Charge(penumbra::StreamType type,
                                             penumbra::SharedBytes bytes) {
    if (bytes.empty()) {
      return bytes;
    }
    const auto held = std::make_shared<const Held>(shared_from_this(), type,
                                                   std::move(bytes));
    return penumbra::SharedBytes::Wrap(held, held->bytes.span());
  }

  [[nodiscard]] std::uint64_t Bytes(penumbra::StreamType type) const {
    return type == penumbra::StreamType::kAudio ? audio_.load() : video_.load();
  }

 private:
  struct Held {
    Held(std::shared_ptr<SampleLedger> owner, penumbra::StreamType stream,
         penumbra::SharedBytes data)
        : ledger(std::move(owner)), type(stream), bytes(std::move(data)) {
      ledger->Counter(type).fetch_add(bytes.size());
    }
    ~Held() { ledger->Counter(type).fetch_sub(bytes.size()); }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;
    Held(Held&&) = delete;
    Held& operator=(Held&&) = delete;

    const std::shared_ptr<SampleLedger> ledger;
    const penumbra::StreamType type;
    const penumbra::SharedBytes bytes;
  };

  [[nodiscard]] std::atomic<std::uint64_t>& Counter(penumbra::StreamType type) {
    return type == penumbra::StreamType::kAudio ? audio_ : video_;
  }

  std::atomic<std::uint64_t> audio_{0};
  std::atomic<std::uint64_t> video_{0};
};

}

#endif
