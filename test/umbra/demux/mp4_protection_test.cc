#include "umbra/demux/mp4_protection.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/demux/mp4_fragment.h"
#include "umbra/demux/mp4_types.h"

namespace umbra::demux {
namespace {

using Bytes = std::vector<uint8_t>;

constexpr std::array<uint8_t, 16> kKeyId = {1, 2,  3,  4,  5,  6,  7,  8,
                                            9, 10, 11, 12, 13, 14, 15, 16};
constexpr std::array<uint8_t, 16> kRotatedKeyId = {
    16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};

void Put32(Bytes& out, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out.push_back(static_cast<uint8_t>(value >> shift));
  }
}

void Put16(Bytes& out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void Append(Bytes& out, std::span<const uint8_t> bytes) {
  out.insert(out.end(), bytes.begin(), bytes.end());
}

Bytes Box(std::string_view type, const Bytes& payload) {
  Bytes out;
  Put32(out, static_cast<uint32_t>(payload.size() + 8));
  out.insert(out.end(), type.begin(), type.end());
  Append(out, payload);
  return out;
}

Bytes FullBox(std::string_view type, uint8_t version, uint32_t flags,
              const Bytes& body) {
  Bytes payload;
  Put32(payload, (static_cast<uint32_t>(version) << 24) | flags);
  Append(payload, body);
  return Box(type, payload);
}

std::span<const uint8_t> Payload(const Bytes& box) {
  return std::span<const uint8_t>(box).subspan(8);
}

Bytes Params(uint8_t pattern, bool is_protected, uint8_t iv_size,
             std::span<const uint8_t> key_id, const Bytes& constant_iv) {
  Bytes out = {pattern, static_cast<uint8_t>(is_protected ? 1 : 0), iv_size};
  Append(out, key_id);
  if (!constant_iv.empty()) {
    out.push_back(static_cast<uint8_t>(constant_iv.size()));
    Append(out, constant_iv);
  }
  return out;
}

Bytes Sinf(std::string_view scheme, uint8_t tenc_version, const Bytes& params) {
  const Bytes frma = {'a', 'v', 'c', '1'};
  Bytes schm(scheme.begin(), scheme.end());
  Put32(schm, 0x00010000);
  Bytes tenc = {0};
  Append(tenc, params);
  Bytes sinf = Box("frma", frma);
  Append(sinf, FullBox("schm", 0, 0, schm));
  Append(sinf, Box("schi", FullBox("tenc", tenc_version, 0, tenc)));
  return Box("sinf", sinf);
}

TEST(Mp4ProtectionTest, ParsesCencTrackEncryption) {
  const Bytes sinf = Sinf("cenc", 0, Params(0x19, true, 8, kKeyId, {}));
  const absl::StatusOr<TrackProtection> protection = ParseSinf(Payload(sinf));
  ASSERT_TRUE(protection.ok()) << protection.status();
  EXPECT_EQ(protection->original_format, FourCc('a', 'v', 'c', '1'));
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCenc);
  EXPECT_TRUE(protection->defaults.is_protected);
  EXPECT_EQ(protection->defaults.per_sample_iv_size, 8);
  EXPECT_EQ(protection->defaults.key_id, kKeyId);
  EXPECT_FALSE(protection->defaults.pattern.has_value());
}

TEST(Mp4ProtectionTest, ParsesCbcsPatternAndConstantIv) {
  const Bytes iv(16, 0xAB);
  const Bytes sinf = Sinf("cbcs", 1, Params(0x19, true, 0, kKeyId, iv));
  const absl::StatusOr<TrackProtection> protection = ParseSinf(Payload(sinf));
  ASSERT_TRUE(protection.ok()) << protection.status();
  EXPECT_EQ(protection->scheme, penumbra::EncryptionScheme::kCbcs);
  ASSERT_TRUE(protection->defaults.pattern.has_value());
  EXPECT_EQ(protection->defaults.pattern->crypt_byte_block, 1);
  EXPECT_EQ(protection->defaults.pattern->skip_byte_block, 9);
  EXPECT_EQ(protection->defaults.constant_iv, iv);
}

TEST(Mp4ProtectionTest, RejectsUnsupportedSchemesAndBadIvSizes) {
  EXPECT_EQ(ParseSinf(Payload(Sinf("cens", 1, Params(0, true, 8, kKeyId, {}))))
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_FALSE(
      ParseSinf(Payload(Sinf("cenc", 0, Params(0, true, 7, kKeyId, {})))).ok());
  EXPECT_FALSE(ParseSinf(Payload(Box("sinf", Box("frma", {1, 2, 3, 4})))).ok());
}

TEST(Mp4ProtectionTest, ParsesSeigGroupsAndRuns) {
  Bytes sgpd = {'s', 'e', 'i', 'g'};
  Put32(sgpd, 20);
  Put32(sgpd, 2);
  Bytes clear = {0};
  Append(clear, Params(0, false, 0, kKeyId, {}));
  Bytes rotated = {0};
  Append(rotated, Params(0, true, 16, kRotatedKeyId, {}));
  Append(sgpd, clear);
  Append(sgpd, rotated);
  const Bytes sgpd_box = FullBox("sgpd", 1, 0, sgpd);
  const auto groups = ParseSeigGroups(Payload(sgpd_box));
  ASSERT_TRUE(groups.ok()) << groups.status();
  ASSERT_EQ(groups->size(), 2U);
  EXPECT_FALSE((*groups)[0].is_protected);
  EXPECT_EQ((*groups)[1].key_id, kRotatedKeyId);
  EXPECT_EQ((*groups)[1].per_sample_iv_size, 16);

  Bytes sbgp = {'s', 'e', 'i', 'g'};
  Put32(sbgp, 2);
  Put32(sbgp, 3);
  Put32(sbgp, 0x10001);
  Put32(sbgp, 1);
  Put32(sbgp, 0);
  const Bytes sbgp_box = FullBox("sbgp", 0, 0, sbgp);
  const auto runs = ParseSeigRuns(Payload(sbgp_box));
  ASSERT_TRUE(runs.ok()) << runs.status();
  ASSERT_EQ(runs->size(), 2U);
  EXPECT_EQ((*runs)[0].sample_count, 3U);
  EXPECT_EQ((*runs)[0].description_index, 0x10001U);

  Bytes other = {'r', 'o', 'l', 'l'};
  Put32(other, 0);
  EXPECT_TRUE(ParseSeigGroups(Payload(FullBox("sgpd", 0, 0, other)))->empty());
}

TEST(Mp4ProtectionTest, ReadsSencEntriesWithSubsamples) {
  Bytes body;
  Put32(body, 2);
  Append(body, Bytes(8, 0x11));
  Put16(body, 1);
  Put16(body, 5);
  Put32(body, 100);
  Append(body, Bytes(8, 0x22));
  Put16(body, 0);
  const Bytes senc = FullBox("senc", 0, 0x2, body);
  const auto box = ParseSenc(Payload(senc));
  ASSERT_TRUE(box.ok()) << box.status();
  EXPECT_TRUE(box->has_subsamples);
  const std::array<uint8_t, 2> iv_sizes = {8, 8};
  const auto entries = ReadSampleEncryptionEntries(*box, iv_sizes);
  ASSERT_TRUE(entries.ok()) << entries.status();
  ASSERT_EQ(entries->size(), 2U);
  EXPECT_EQ((*entries)[0].iv, Bytes(8, 0x11));
  ASSERT_EQ((*entries)[0].subsamples.size(), 1U);
  EXPECT_EQ(
      (*entries)[0].subsamples[0],
      (penumbra::SubsampleEntry{.clear_bytes = 5, .encrypted_bytes = 100}));
  EXPECT_TRUE((*entries)[1].subsamples.empty());

  const std::array<uint8_t, 1> one = {8};
  EXPECT_FALSE(ReadSampleEncryptionEntries(*box, one).ok());
  const std::array<uint8_t, 2> wide = {16, 16};
  EXPECT_FALSE(ReadSampleEncryptionEntries(*box, wide).ok());
}

TEST(Mp4ProtectionTest, ParsesPiffSampleEncryptionOverride) {
  Bytes payload = {0xA2, 0x39, 0x4F, 0x52, 0x5A, 0x9B, 0x4F, 0x14,
                   0xA2, 0x44, 0x6C, 0x42, 0x7C, 0x64, 0x8D, 0xF4};
  Put32(payload, 0x1);
  payload.insert(payload.end(), {0, 0, 1, 8});
  Append(payload, kRotatedKeyId);
  Put32(payload, 1);
  Append(payload, Bytes(8, 0x33));
  ASSERT_TRUE(IsPiffSampleEncryption(payload));
  const auto box = ParsePiffSenc(payload);
  ASSERT_TRUE(box.ok()) << box.status();
  ASSERT_TRUE(box->override_params.has_value());
  EXPECT_EQ(box->override_params->key_id, kRotatedKeyId);
  EXPECT_EQ(box->sample_count, 1U);
  EXPECT_FALSE(IsPiffSampleEncryption(Bytes(16, 0)));
}

TEST(Mp4ProtectionTest, ParsesAuxiliaryInformationTables) {
  Bytes saiz_body;
  Put32(saiz_body, FourCc('c', 'e', 'n', 'c'));
  Put32(saiz_body, 0);
  saiz_body.push_back(0);
  Put32(saiz_body, 2);
  saiz_body.insert(saiz_body.end(), {8, 16});
  const Bytes saiz = FullBox("saiz", 0, 0x1, saiz_body);
  const auto sizes = ParseSaiz(Payload(saiz));
  ASSERT_TRUE(sizes.ok()) << sizes.status();
  EXPECT_EQ(sizes->sample_count, 2U);
  EXPECT_EQ(sizes->sizes, (Bytes{8, 16}));

  Bytes saio_body;
  Put32(saio_body, 1);
  Put32(saio_body, 0);
  Put32(saio_body, 1234);
  const Bytes saio = FullBox("saio", 1, 0, saio_body);
  const auto offsets = ParseSaio(Payload(saio));
  ASSERT_TRUE(offsets.ok()) << offsets.status();
  EXPECT_EQ(*offsets, (std::vector<uint64_t>{1234}));

  Bytes aux(8, 0x44);
  Put16(aux, 1);
  Put16(aux, 3);
  Put32(aux, 9);
  const auto entry = ParseSampleAuxiliaryInfo(aux, 8);
  ASSERT_TRUE(entry.ok()) << entry.status();
  EXPECT_EQ(entry->subsamples.size(), 1U);
  EXPECT_TRUE(ParseSampleAuxiliaryInfo(Bytes(8, 0), 8)->subsamples.empty());
}

TEST(Mp4ProtectionTest, BuildsSampleEncryption) {
  TrackProtection track;
  track.scheme = penumbra::EncryptionScheme::kCbcs;
  track.defaults.is_protected = true;
  track.defaults.key_id = kKeyId;
  track.defaults.pattern =
      penumbra::EncryptionPattern{.crypt_byte_block = 1, .skip_byte_block = 9};
  track.defaults.constant_iv = Bytes(8, 0x55);
  const auto info =
      MakeSampleEncryption(track, track.defaults, SampleAuxiliaryInfo{});
  ASSERT_NE(info, nullptr);
  Bytes padded(8, 0x55);
  padded.resize(16, 0);
  EXPECT_EQ(info->iv, padded);
  EXPECT_EQ(info->key_id, kKeyId);
  EXPECT_TRUE(info->pattern.has_value());

  const ProtectionParams clear;
  EXPECT_EQ(MakeSampleEncryption(track, clear, SampleAuxiliaryInfo{}), nullptr);
}

Bytes ProtectedMoof(bool with_senc, uint32_t aux_offset) {
  Bytes tfhd;
  Put32(tfhd, 1);
  Bytes trun;
  Put32(trun, 2);
  Put32(trun, 0);
  Put32(trun, 10);
  Put32(trun, 20);
  Bytes traf = FullBox("tfhd", 0, 0x020000, tfhd);
  Bytes tfdt;
  Put32(tfdt, 0);
  Append(traf, FullBox("tfdt", 0, 0, tfdt));
  Append(traf, FullBox("trun", 0, 0x000201, trun));
  if (with_senc) {
    Bytes senc;
    Put32(senc, 2);
    Append(senc, Bytes(8, 0x01));
    Append(senc, Bytes(8, 0x02));
    Append(traf, FullBox("senc", 0, 0, senc));
  } else {
    Bytes saiz = {8};
    Put32(saiz, 2);
    Append(traf, FullBox("saiz", 0, 0, saiz));
    Bytes saio;
    Put32(saio, 1);
    Put32(saio, aux_offset);
    Append(traf, FullBox("saio", 0, 0, saio));
    Bytes aux = Bytes(8, 0x01);
    Append(aux, Bytes(8, 0x02));
    Append(traf, Box("free", aux));
  }
  return Box("moof", Box("traf", traf));
}

TrackDef ProtectedTrack() {
  TrackDef track;
  track.track_id = 1;
  track.timescale = 1000;
  SampleEntryInfo entry;
  TrackProtection protection;
  protection.defaults.is_protected = true;
  protection.defaults.per_sample_iv_size = 8;
  protection.defaults.key_id = kKeyId;
  entry.protection = protection;
  track.entries.push_back(entry);
  return track;
}

absl::StatusOr<Fragment> ParseProtectedMoof(const Bytes& moof) {
  static const std::vector<TrackDef> tracks = {ProtectedTrack()};
  static const std::vector<std::optional<int64_t>> expected = {std::nullopt};
  const FragmentContext context{
      .tracks = &tracks, .expected_dts = &expected, .sample_budget = 100};
  return ParseMoof(Payload(moof), 0, moof.size(), context);
}

TEST(Mp4ProtectionFragmentTest, AttachesSencEntriesToSamples) {
  const auto fragment = ParseProtectedMoof(ProtectedMoof(true, 0));
  ASSERT_TRUE(fragment.ok()) << fragment.status();
  const SampleList& samples = fragment->tracks.at(0).samples;
  ASSERT_EQ(samples.size(), 2U);
  ASSERT_NE(samples[1].encryption, nullptr);
  EXPECT_EQ(samples[1].encryption->iv, Bytes(8, 0x02));
  EXPECT_EQ(samples[1].encryption->key_id, kKeyId);
}

TEST(Mp4ProtectionFragmentTest, ReadsAuxiliaryInformationThroughSaio) {
  const Bytes probe = ProtectedMoof(false, 0);
  const auto aux_offset = static_cast<uint32_t>(probe.size() - 16);
  const auto fragment = ParseProtectedMoof(ProtectedMoof(false, aux_offset));
  ASSERT_TRUE(fragment.ok()) << fragment.status();
  const SampleList& samples = fragment->tracks.at(0).samples;
  ASSERT_EQ(samples.size(), 2U);
  ASSERT_NE(samples[0].encryption, nullptr);
  EXPECT_EQ(samples[0].encryption->iv, Bytes(8, 0x01));
  EXPECT_EQ(samples[1].encryption->iv, Bytes(8, 0x02));
  EXPECT_EQ(ParseProtectedMoof(ProtectedMoof(false, 4096)).status().code(),
            absl::StatusCode::kUnimplemented);
}

TEST(Mp4ProtectionFragmentTest, RejectsProtectedFragmentsWithoutIvs) {
  Bytes tfhd;
  Put32(tfhd, 1);
  Bytes trun;
  Put32(trun, 1);
  Put32(trun, 0);
  Put32(trun, 10);
  Bytes traf = FullBox("tfhd", 0, 0x020000, tfhd);
  Append(traf, FullBox("trun", 0, 0x000201, trun));
  const Bytes moof = Box("moof", Box("traf", traf));
  EXPECT_FALSE(ParseProtectedMoof(moof).ok());
}

}
}
