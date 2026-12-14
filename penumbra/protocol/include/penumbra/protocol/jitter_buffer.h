#ifndef PENUMBRA_PROTOCOL_JITTER_BUFFER_H_
#define PENUMBRA_PROTOCOL_JITTER_BUFFER_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace penumbra::protocol {

struct JitterBufferConfig {
  int64_t reorder_window_us = 200000;
  std::size_t max_packets = 1024;
  int64_t resynchronise_distance = 3000;
};

struct JitterPacket {
  uint16_t sequence = 0;
  uint32_t timestamp = 0;
  int64_t arrival_us = 0;
  std::vector<uint8_t> payload;
};

struct JitterRelease {
  JitterPacket packet;
  uint32_t lost_before = 0;
  bool discontinuity = false;
};

enum class JitterPushResult {
  kQueued,
  kDuplicate,
  kLate,
  kResynchronised,
};

struct JitterBufferStats {
  uint64_t received = 0;
  uint64_t released = 0;
  uint64_t duplicates = 0;
  uint64_t late = 0;
  uint64_t reordered = 0;
  uint64_t lost = 0;
  uint64_t resynchronisations = 0;
  uint64_t overflow_releases = 0;
  std::size_t max_depth = 0;
};

class JitterBuffer {
 public:
  explicit JitterBuffer(JitterBufferConfig config);

  JitterPushResult Push(JitterPacket packet);
  std::vector<JitterRelease> Release(int64_t now_us);
  std::vector<JitterRelease> Flush();
  void Reset();

  [[nodiscard]] std::optional<int64_t> NextDeadlineUs() const;
  [[nodiscard]] std::size_t Depth() const;
  [[nodiscard]] const JitterBufferStats& Stats() const;

 private:
  void DrainBufferedInto(std::vector<JitterRelease>& out);

  JitterBufferConfig config_;
  std::map<int64_t, JitterPacket> packets_;
  std::vector<JitterRelease> ready_;
  int64_t next_expected_ = 0;
  int64_t highest_ = 0;
  bool started_ = false;
  bool discontinuity_pending_ = false;
  JitterBufferStats stats_;
};

}

#endif
