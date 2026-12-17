#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "fuzz_target.h"
#include "umbra/codec/pssh.h"
#include "umbra/demux/mp4_protection.h"
#include "umbra/manifest/protection.h"

namespace {

constexpr std::size_t kMaxSamples = 4096;

std::vector<std::uint8_t> IvSizes(std::uint8_t pattern, std::uint32_t count) {
  std::vector<std::uint8_t> sizes;
  sizes.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t choice = pattern % 4 == 3 ? index % 3 : pattern % 4;
    sizes.push_back(static_cast<std::uint8_t>(choice * 8));
  }
  return sizes;
}

void CheckEntries(const umbra::demux::SampleEncryptionBox& box,
                  std::uint8_t pattern) {
  if (box.sample_count > kMaxSamples) {
    return;
  }
  const std::vector<std::uint8_t> sizes = IvSizes(pattern, box.sample_count);
  const auto entries = umbra::demux::ReadSampleEncryptionEntries(box, sizes);
  if (!entries.ok() || entries->empty()) {
    return;
  }
  umbra::demux::TrackProtection track;
  track.defaults.is_protected = true;
  track.defaults.per_sample_iv_size = sizes.front();
  const umbra::demux::ProtectionParams params =
      box.override_params.value_or(track.defaults);
  static_cast<void>(
      umbra::demux::MakeSampleEncryption(track, params, entries->front()));
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size < 2) {
    return 0;
  }
  const std::span<const std::uint8_t> input(data, size);
  const std::uint8_t selector = input.front();
  const std::uint8_t pattern = input.subspan(1).front();
  const std::span<const std::uint8_t> payload = input.subspan(2);
  switch (selector % 10) {
    case 0:
      static_cast<void>(umbra::codec::ParseProtectionSystemHeader(payload));
      break;
    case 1: {
      const auto protection = umbra::demux::ParseSinf(payload);
      if (protection.ok()) {
        static_cast<void>(
            umbra::demux::IsProtectedSampleEntry(protection->original_format));
      }
      break;
    }
    case 2:
      static_cast<void>(umbra::demux::ParseSeigGroups(payload));
      break;
    case 3:
      static_cast<void>(umbra::demux::ParseSeigRuns(payload));
      break;
    case 4: {
      const auto box = umbra::demux::ParseSenc(payload);
      if (box.ok()) {
        CheckEntries(*box, pattern);
      }
      break;
    }
    case 5: {
      if (!umbra::demux::IsPiffSampleEncryption(payload)) {
        break;
      }
      const auto box = umbra::demux::ParsePiffSenc(payload);
      if (box.ok()) {
        CheckEntries(*box, pattern);
      }
      break;
    }
    case 6:
      static_cast<void>(umbra::demux::ParseSaiz(payload));
      break;
    case 7:
      static_cast<void>(umbra::demux::ParseSaio(payload));
      break;
    case 8:
      static_cast<void>(
          umbra::demux::ParseSampleAuxiliaryInfo(payload, pattern % 17));
      break;
    default:
      static_cast<void>(umbra::manifest::ProtectionHeaderSystemId(payload));
      static_cast<void>(umbra::manifest::PlayReadyHeaderBox(payload));
      break;
  }
  return 0;
}
