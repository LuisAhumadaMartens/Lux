#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/codec/pssh.h"
#include "umbra/demux/mp4_demuxer.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/encrypted_events.h"

namespace umbra::demux::test {
namespace {

std::string FixturePath(const std::string& name) {
  return std::string(LUX_DEMUX_FIXTURE_DIR) + "/" + name;
}

Bytes ReadFile(const std::string& name) {
  std::ifstream stream(FixturePath(name), std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::string Hex(std::span<const uint8_t> bytes) {
  return absl::BytesToHexString(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string RenderEncryption(const penumbra::EncryptionInfo& info) {
  std::string text = absl::StrCat(
      R"({"scheme":")",
      info.scheme == penumbra::EncryptionScheme::kCbcs ? "cbcs" : "cenc",
      R"(","key_id":")", Hex(info.key_id), R"(","iv":")", Hex(info.iv), R"(")");
  if (info.pattern.has_value()) {
    absl::StrAppend(&text, R"(,"pattern":[)", info.pattern->crypt_byte_block,
                    ",", info.pattern->skip_byte_block, "]");
  }
  std::vector<std::string> subsamples;
  subsamples.reserve(info.subsamples.size());
  for (const penumbra::SubsampleEntry& entry : info.subsamples) {
    subsamples.push_back(
        absl::StrCat("[", entry.clear_bytes, ",", entry.encrypted_bytes, "]"));
  }
  absl::StrAppend(&text, R"(,"subsamples":[)", absl::StrJoin(subsamples, ","),
                  "]}");
  return text;
}

std::string RenderProtection(const RecordingOutput& output) {
  std::string text = "{\"streams\":[\n";
  for (size_t index = 0; index < output.streams.size(); ++index) {
    const penumbra::StreamInfo& stream = output.streams[index];
    absl::StrAppend(&text, R"({"track_id":)", stream.track_id, R"(,"codec":")",
                    penumbra::CodecName(stream.codec), "\",\"samples\":[\n");
    const std::vector<penumbra::EncodedSample> samples =
        output.SamplesOf(stream.track_id);
    for (size_t sample = 0; sample < samples.size(); ++sample) {
      const std::optional<penumbra::EncryptionInfo>& info =
          samples[sample].encryption;
      absl::StrAppend(&text, "{\"dts\":", samples[sample].dts.value,
                      ",\"encryption\":",
                      info.has_value() ? RenderEncryption(*info) : "null", "}",
                      sample + 1 < samples.size() ? ",\n" : "\n");
    }
    absl::StrAppend(&text, "]}",
                    index + 1 < output.streams.size() ? ",\n" : "\n");
  }
  absl::StrAppend(&text, "]}\n");
  return text;
}

void DemuxFixture(const std::string& name, size_t chunk,
                  RecordingOutput& output) {
  Mp4Demuxer demuxer(output);
  const DriveResult result = DriveBytes(demuxer, ReadFile(name), chunk);
  EXPECT_TRUE(result.status.ok()) << result.status;
}

class ProtectionGoldenTest : public ::testing::TestWithParam<const char*> {};

TEST_P(ProtectionGoldenTest, SampleEncryptionMatchesGoldenJson) {
  const std::string name = GetParam();
  const std::string golden_name = name + ".protection.json";
  for (const size_t chunk : {size_t{1} << 20, size_t{1500}}) {
    RecordingOutput output;
    DemuxFixture(name, chunk, output);
    ASSERT_FALSE(output.samples.empty());
    for (const penumbra::EncodedSample& sample : output.samples) {
      EXPECT_EQ(penumbra::ValidateEncryption(sample),
                penumbra::EncryptionCheck::kValid)
          << sample.ToString();
    }
    const std::string rendered = RenderProtection(output);
    const Bytes golden = ReadFile(golden_name);
    EXPECT_EQ(rendered, std::string(golden.begin(), golden.end()))
        << "chunk " << chunk;
  }
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProtectionGoldenTest,
                         ::testing::Values("cenc_video.mp4", "cbcs_video.mp4",
                                           "cbcs_audio.m4a",
                                           "key_rotation_video.mp4"));

std::set<std::string> KeyIds(const RecordingOutput& output) {
  std::set<std::string> key_ids;
  for (const penumbra::EncodedSample& sample : output.samples) {
    if (sample.encryption.has_value()) {
      key_ids.insert(Hex(sample.encryption->key_id));
    }
  }
  return key_ids;
}

TEST(ProtectionFixtureTest, CencSamplesUsePerSampleIvsAndSubsamples) {
  RecordingOutput output;
  DemuxFixture("cenc_video.mp4", 1 << 20, output);
  ASSERT_FALSE(output.samples.empty());
  for (const penumbra::EncodedSample& sample : output.samples) {
    ASSERT_TRUE(sample.encryption.has_value());
    EXPECT_EQ(sample.encryption->scheme, penumbra::EncryptionScheme::kCenc);
    EXPECT_EQ(Hex(sample.encryption->key_id),
              "a7e61c373e219033c21091fa607bf3b8");
    EXPECT_FALSE(sample.encryption->subsamples.empty());
    EXPECT_FALSE(sample.encryption->pattern.has_value());
  }
}

TEST(ProtectionFixtureTest, CbcsClearLeadIsUnencryptedThenPatterned) {
  RecordingOutput output;
  DemuxFixture("cbcs_video.mp4", 1 << 20, output);
  ASSERT_FALSE(output.samples.empty());
  EXPECT_FALSE(output.samples.front().encryption.has_value());
  ASSERT_TRUE(output.samples.back().encryption.has_value());
  const penumbra::EncryptionInfo& info = *output.samples.back().encryption;
  EXPECT_EQ(info.scheme, penumbra::EncryptionScheme::kCbcs);
  EXPECT_EQ(info.iv.size(), 16U);
  ASSERT_TRUE(info.pattern.has_value());
  EXPECT_EQ(info.pattern->crypt_byte_block, 1);
  EXPECT_EQ(info.pattern->skip_byte_block, 9);
}

TEST(ProtectionFixtureTest, KeyRotationChangesTheKeyIdEachSegment) {
  RecordingOutput output;
  DemuxFixture("key_rotation_video.mp4", 1 << 20, output);
  EXPECT_EQ(KeyIds(output).size(), 2U);
  ASSERT_TRUE(output.samples.front().encryption.has_value());
  ASSERT_TRUE(output.samples.back().encryption.has_value());
  EXPECT_NE(output.samples.front().encryption->key_id,
            output.samples.back().encryption->key_id);
}

drm::ProtectionHeaderBox ToHeaderBox(
    const codec::ProtectionSystemHeader& header) {
  drm::ProtectionHeaderBox box;
  box.key_ids = header.key_ids;
  const std::span<const uint8_t> payload = header.payload.span();
  const auto size = static_cast<uint32_t>(payload.size() + 8);
  box.box = {static_cast<uint8_t>(size >> 24),
             static_cast<uint8_t>(size >> 16),
             static_cast<uint8_t>(size >> 8),
             static_cast<uint8_t>(size),
             'p',
             's',
             's',
             'h'};
  box.box.insert(box.box.end(), payload.begin(), payload.end());
  return box;
}

TEST(ProtectionFixtureTest, KeyRotationRaisesOneEncryptedEventPerNewKeyId) {
  RecordingOutput output;
  DemuxFixture("key_rotation_video.mp4", 1500, output);
  ASSERT_FALSE(output.protection_headers.empty());
  std::vector<drm::ProtectionHeaderBox> boxes;
  boxes.reserve(output.protection_headers.size());
  for (const codec::ProtectionSystemHeader& header :
       output.protection_headers) {
    boxes.push_back(ToHeaderBox(header));
  }
  drm::EncryptedEventTracker tracker;
  tracker.AddProtectionHeaders(boxes);
  std::vector<drm::EncryptedEvent> events;
  for (const penumbra::EncodedSample& sample : output.samples) {
    ASSERT_TRUE(sample.encryption.has_value());
    if (auto event = tracker.OnKeyId(sample.encryption->key_id)) {
      events.push_back(std::move(*event));
    }
  }
  ASSERT_EQ(events.size(), KeyIds(output).size());
  ASSERT_EQ(events.size(), 2U);
  EXPECT_NE(events[0].key_id, events[1].key_id);
  for (const drm::EncryptedEvent& event : events) {
    EXPECT_EQ(event.init_data_type, drm::InitDataType::kCenc);
    EXPECT_FALSE(event.init_data.empty());
  }
}

}
}
