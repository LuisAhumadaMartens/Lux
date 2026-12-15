#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "fuzz_target.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/packed_audio_demuxer.h"
#include "umbra/drm/hls_sample_aes.h"

namespace {

void Check(bool condition) {
  if (!condition) {
    std::abort();
  }
}

class XorCipher final : public penumbra::Aes128Cipher {
 public:
  bool DecryptCtr(std::span<const uint8_t> counter,
                  std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(counter);
    return Xor(input, output);
  }
  bool DecryptCbc(std::span<const uint8_t> iv, std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(iv);
    return input.size() % 16 == 0 && Xor(input, output);
  }

 private:
  static bool Xor(std::span<const uint8_t> input, std::span<uint8_t> output) {
    if (input.size() != output.size()) {
      return false;
    }
    std::ranges::transform(input, output.begin(), [](uint8_t value) {
      return static_cast<uint8_t>(value ^ 0x5aU);
    });
    return true;
  }
};

class FuzzOutput final : public umbra::demux::DemuxerOutput {
 public:
  void OnStreams(std::vector<penumbra::StreamInfo> streams) override {
    for (const penumbra::StreamInfo& stream : streams) {
      Check(stream.time_base.is_positive());
    }
  }
  void OnMetadataStream(
      const umbra::demux::MetadataStreamInfo& stream) override {
    Check(stream.stream_id != 0);
  }
  void OnSeekMap(std::shared_ptr<const umbra::demux::SeekMap> map) override {
    static_cast<void>(map);
  }
  void OnSample(penumbra::EncodedSample sample) override {
    Check(sample.pts.is_known());
    Check(sample.duration.is_known());
  }
  void OnTimedMetadata(umbra::demux::TimedMetadataItem item) override {
    Check(item.stream_id != 0);
  }
  void OnProducerReferenceTime(
      const umbra::demux::ProducerReferenceTime& reference) override {
    static_cast<void>(reference);
  }
};

constexpr std::array<uint8_t, 16> kIv = {0, 1, 2,  3,  4,  5,  6,  7,
                                         8, 9, 10, 11, 12, 13, 14, 15};

void DecryptDirectly(umbra::drm::HlsSampleAesCodec codec,
                     std::span<const uint8_t> payload) {
  XorCipher cipher;
  const absl::StatusOr<std::vector<uint8_t>> clear =
      umbra::drm::DecryptHlsSampleAes(codec, cipher, kIv, payload);
  if (clear.ok()) {
    Check(clear->size() <= payload.size());
    if (codec != umbra::drm::HlsSampleAesCodec::kH264) {
      Check(clear->size() == payload.size());
    }
  } else {
    Check(clear.status().code() == absl::StatusCode::kDataLoss);
  }
}

void DemuxPacked(umbra::demux::PackedAudioKind kind,
                 std::span<const uint8_t> bytes) {
  FuzzOutput output;
  std::unique_ptr<umbra::demux::PackedAudioDemuxer> demuxer;
  umbra::drm::HlsSampleAesCodec codec = umbra::drm::HlsSampleAesCodec::kAac;
  switch (kind) {
    case umbra::demux::PackedAudioKind::kAdts:
      demuxer = std::make_unique<umbra::demux::AdtsDemuxer>(output);
      break;
    case umbra::demux::PackedAudioKind::kAc3:
      demuxer = std::make_unique<umbra::demux::Ac3Demuxer>(output);
      codec = umbra::drm::HlsSampleAesCodec::kAc3;
      break;
    case umbra::demux::PackedAudioKind::kEac3:
      demuxer = std::make_unique<umbra::demux::Eac3Demuxer>(output);
      codec = umbra::drm::HlsSampleAesCodec::kEac3;
      break;
    case umbra::demux::PackedAudioKind::kMp3:
      return;
  }
  auto cipher = std::make_shared<XorCipher>();
  Check(
      demuxer
          ->SetFrameDecryptor([cipher, codec](std::span<const uint8_t> frame) {
            return umbra::drm::DecryptHlsSampleAes(codec, *cipher, kIv, frame);
          })
          .ok());
  demuxer->SetSourceInfo(bytes.size(), true);
  size_t offset = 0;
  for (size_t step_count = 0; step_count < 200000; ++step_count) {
    const auto step = demuxer->Step();
    if (!step.ok()) {
      return;
    }
    if (step->kind == umbra::demux::StepKind::kEndOfStream) {
      return;
    }
    if (step->kind == umbra::demux::StepKind::kNeedMoreData) {
      if (offset == bytes.size()) {
        demuxer->EndOfInput();
        continue;
      }
      const size_t count = std::min<size_t>(64, bytes.size() - offset);
      Check(demuxer
                ->Append(offset, penumbra::SharedBytes::Copy(
                                     bytes.subspan(offset, count)))
                .ok());
      offset += count;
    }
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size == 0) {
    return 0;
  }
  const std::span<const uint8_t> input(data, size);
  const std::span<const uint8_t> bytes = input.subspan(1);
  switch (input.front() % 7U) {
    case 0:
      DecryptDirectly(umbra::drm::HlsSampleAesCodec::kH264, bytes);
      break;
    case 1:
      DecryptDirectly(umbra::drm::HlsSampleAesCodec::kAac, bytes);
      break;
    case 2:
      DecryptDirectly(umbra::drm::HlsSampleAesCodec::kAc3, bytes);
      break;
    case 3:
      DecryptDirectly(umbra::drm::HlsSampleAesCodec::kEac3, bytes);
      break;
    case 4:
      DemuxPacked(umbra::demux::PackedAudioKind::kAdts, bytes);
      break;
    case 5:
      DemuxPacked(umbra::demux::PackedAudioKind::kAc3, bytes);
      break;
    default:
      DemuxPacked(umbra::demux::PackedAudioKind::kEac3, bytes);
      break;
  }
  return 0;
}
