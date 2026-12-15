#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <vector>

#include "fuzz_target.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/packed_audio_demuxer.h"
#include "umbra/drm/hls_sample_aes.h"

namespace {

class XorCipher final : public penumbra::Aes128Cipher {
 public:
  bool DecryptCtr(std::span<const std::uint8_t> counter,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    return Apply(counter, input, output);
  }

  bool DecryptCbc(std::span<const std::uint8_t> iv,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    return input.size() % 16 == 0 && Apply(iv, input, output);
  }

 private:
  static bool Apply(std::span<const std::uint8_t> iv,
                    std::span<const std::uint8_t> input,
                    std::span<std::uint8_t> output) {
    if (iv.size() != 16 || input.size() != output.size()) {
      return false;
    }
    for (std::size_t index = 0; index < input.size(); ++index) {
      output[index] = input[index] ^ iv[index % 16];
    }
    return true;
  }
};

constexpr std::array<umbra::drm::HlsSampleAesCodec, 4> kCodecs = {
    umbra::drm::HlsSampleAesCodec::kH264, umbra::drm::HlsSampleAesCodec::kAac,
    umbra::drm::HlsSampleAesCodec::kAc3, umbra::drm::HlsSampleAesCodec::kEac3};

constexpr std::uint8_t kPackedDemuxerFlag = 0x40;
constexpr std::size_t kAppendChunk = 64;
constexpr std::size_t kMaxSteps = 200000;

void Check(bool condition) {
  if (!condition) {
    std::abort();
  }
}

class CheckingOutput final : public umbra::demux::DemuxerOutput {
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

void DemuxPacked(std::uint8_t selector, std::span<const std::uint8_t> iv,
                 std::span<const std::uint8_t> bytes) {
  CheckingOutput output;
  std::unique_ptr<umbra::demux::PackedAudioDemuxer> demuxer;
  umbra::drm::HlsSampleAesCodec codec = umbra::drm::HlsSampleAesCodec::kAac;
  switch (selector % 3U) {
    case 0:
      demuxer = std::make_unique<umbra::demux::AdtsDemuxer>(output);
      break;
    case 1:
      demuxer = std::make_unique<umbra::demux::Ac3Demuxer>(output);
      codec = umbra::drm::HlsSampleAesCodec::kAc3;
      break;
    default:
      demuxer = std::make_unique<umbra::demux::Eac3Demuxer>(output);
      codec = umbra::drm::HlsSampleAesCodec::kEac3;
      break;
  }
  auto cipher = std::make_shared<XorCipher>();
  const std::vector<std::uint8_t> iv_copy(iv.begin(), iv.end());
  Check(demuxer
            ->SetFrameDecryptor(
                [cipher, codec, iv_copy](std::span<const std::uint8_t> frame) {
                  return umbra::drm::DecryptHlsSampleAes(codec, *cipher,
                                                         iv_copy, frame);
                })
            .ok());
  demuxer->SetSourceInfo(bytes.size(), true);
  std::size_t offset = 0;
  for (std::size_t step_count = 0; step_count < kMaxSteps; ++step_count) {
    const auto step = demuxer->Step();
    if (!step.ok() || step->kind == umbra::demux::StepKind::kEndOfStream) {
      return;
    }
    if (step->kind != umbra::demux::StepKind::kNeedMoreData) {
      continue;
    }
    if (offset == bytes.size()) {
      demuxer->EndOfInput();
      continue;
    }
    const std::size_t count = std::min(kAppendChunk, bytes.size() - offset);
    Check(demuxer
              ->Append(offset, penumbra::SharedBytes::Copy(
                                   bytes.subspan(offset, count)))
              .ok());
    offset += count;
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  std::span<const std::uint8_t> input(data, size);
  if (input.empty()) {
    return 0;
  }
  const std::uint8_t selector = input.front();
  input = input.subspan(1);
  const std::size_t iv_size = (selector & 0x80U) == 0 ? 16 : selector & 0x1fU;
  if (input.size() < iv_size) {
    return 0;
  }
  const std::span<const std::uint8_t> iv = input.first(iv_size);
  if ((selector & kPackedDemuxerFlag) != 0) {
    DemuxPacked(selector, iv, input.subspan(iv_size));
    return 0;
  }
  XorCipher cipher;
  static_cast<void>(
      umbra::drm::DecryptHlsSampleAes(kCodecs.at(selector % kCodecs.size()),
                                      cipher, iv, input.subspan(iv_size)));
  return 0;
}
