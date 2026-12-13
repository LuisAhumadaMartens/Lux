#include "umbra/demux/mp4_protection.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/base/status.h"
#include "umbra/codec/reader_util.h"
#include "umbra/demux/mp4_box.h"
#include "umbra/demux/mp4_types.h"

namespace umbra::demux {
namespace {

constexpr uint32_t kEncv = FourCc('e', 'n', 'c', 'v');
constexpr uint32_t kEnca = FourCc('e', 'n', 'c', 'a');
constexpr uint32_t kFrma = FourCc('f', 'r', 'm', 'a');
constexpr uint32_t kSchm = FourCc('s', 'c', 'h', 'm');
constexpr uint32_t kSchi = FourCc('s', 'c', 'h', 'i');
constexpr uint32_t kTenc = FourCc('t', 'e', 'n', 'c');
constexpr uint32_t kSeig = FourCc('s', 'e', 'i', 'g');
constexpr uint32_t kCenc = FourCc('c', 'e', 'n', 'c');
constexpr uint32_t kCbcs = FourCc('c', 'b', 'c', 's');
constexpr uint32_t kSencSubsamples = 0x2;
constexpr uint32_t kPiffOverride = 0x1;
constexpr uint32_t kAuxInfoType = 0x1;
constexpr size_t kKeyIdBytes = 16;
constexpr size_t kMaxSeigEntries = 1024;
constexpr std::array<uint8_t, 16> kPiffSencUuid = {
    0xA2, 0x39, 0x4F, 0x52, 0x5A, 0x9B, 0x4F, 0x14,
    0xA2, 0x44, 0x6C, 0x42, 0x7C, 0x64, 0x8D, 0xF4};

absl::StatusOr<uint32_t> ReadVersionAndFlags(codec::RecordReader& reader,
                                             uint8_t& version) {
  LUX_ASSIGN_OR_RETURN(const uint32_t word, reader.U32());
  version = static_cast<uint8_t>(word >> 24);
  return word & 0x00FFFFFF;
}

absl::Status ReadKeyId(codec::RecordReader& reader,
                       std::array<uint8_t, 16>& key_id) {
  LUX_ASSIGN_OR_RETURN(const std::span<const uint8_t> bytes,
                       reader.Take(kKeyIdBytes));
  std::ranges::copy(bytes, key_id.begin());
  return absl::OkStatus();
}

absl::Status CheckIvSize(uint8_t size) {
  if (size != 0 && size != 8 && size != 16) {
    return codec::Corrupt(absl::StrCat("invalid IV size ", size));
  }
  return absl::OkStatus();
}

absl::StatusOr<ProtectionParams> ReadParams(codec::RecordReader& reader) {
  ProtectionParams params;
  LUX_ASSIGN_OR_RETURN(const uint8_t pattern, reader.U8());
  const auto crypt = static_cast<uint8_t>(pattern >> 4);
  const auto skip = static_cast<uint8_t>(pattern & 0x0F);
  if (crypt != 0 || skip != 0) {
    params.pattern = penumbra::EncryptionPattern{.crypt_byte_block = crypt,
                                                 .skip_byte_block = skip};
  }
  LUX_ASSIGN_OR_RETURN(const uint8_t is_protected, reader.U8());
  params.is_protected = is_protected != 0;
  LUX_ASSIGN_OR_RETURN(params.per_sample_iv_size, reader.U8());
  LUX_RETURN_IF_ERROR(CheckIvSize(params.per_sample_iv_size));
  LUX_RETURN_IF_ERROR(ReadKeyId(reader, params.key_id));
  if (params.is_protected && params.per_sample_iv_size == 0) {
    LUX_ASSIGN_OR_RETURN(const uint8_t size, reader.U8());
    if (size != 8 && size != 16) {
      return codec::Corrupt("invalid constant IV size");
    }
    LUX_ASSIGN_OR_RETURN(const std::span<const uint8_t> iv, reader.Take(size));
    params.constant_iv.assign(iv.begin(), iv.end());
  }
  return params;
}

absl::StatusOr<ProtectionParams> ReadSeigEntry(codec::RecordReader& reader,
                                               uint8_t version,
                                               uint32_t default_length) {
  uint32_t length = default_length;
  if (version == 1 && default_length == 0) {
    LUX_ASSIGN_OR_RETURN(length, reader.U32());
  }
  const size_t start = reader.position();
  LUX_RETURN_IF_ERROR(reader.Skip(1));
  LUX_ASSIGN_OR_RETURN(ProtectionParams params, ReadParams(reader));
  if (version == 1) {
    const size_t used = reader.position() - start;
    if (used > length) {
      return codec::Corrupt("seig entry exceeds its declared length");
    }
    LUX_RETURN_IF_ERROR(reader.Skip(length - used));
  }
  return params;
}

absl::StatusOr<ProtectionParams> ParseTenc(std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "tenc");
  uint8_t version = 0;
  LUX_RETURN_IF_ERROR(ReadVersionAndFlags(reader, version).status());
  LUX_RETURN_IF_ERROR(reader.Skip(1));
  LUX_ASSIGN_OR_RETURN(ProtectionParams params, ReadParams(reader));
  if (version == 0) {
    params.pattern.reset();
  }
  return params;
}

absl::StatusOr<uint32_t> ParseSchm(std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "schm");
  uint8_t version = 0;
  LUX_RETURN_IF_ERROR(ReadVersionAndFlags(reader, version).status());
  return reader.U32();
}

absl::StatusOr<const ChildBox*> RequireChild(
    const std::vector<ChildBox>& children, uint32_t type,
    std::string_view what) {
  const auto found = std::ranges::find(children, type, &ChildBox::type);
  if (found == children.end()) {
    return codec::Corrupt(absl::StrCat("sinf has no ", what, " box"));
  }
  return &*found;
}

absl::StatusOr<SampleAuxiliaryInfo> ReadAuxEntry(codec::RecordReader& reader,
                                                 uint8_t iv_size,
                                                 bool has_subsamples) {
  SampleAuxiliaryInfo info;
  LUX_ASSIGN_OR_RETURN(const std::span<const uint8_t> iv, reader.Take(iv_size));
  info.iv.assign(iv.begin(), iv.end());
  if (!has_subsamples) {
    return info;
  }
  LUX_ASSIGN_OR_RETURN(const uint16_t count, reader.U16());
  if (static_cast<size_t>(count) * 6 > reader.remaining()) {
    return codec::Corrupt("subsample count exceeds the box");
  }
  info.subsamples.reserve(count);
  for (uint16_t index = 0; index < count; ++index) {
    penumbra::SubsampleEntry entry;
    LUX_ASSIGN_OR_RETURN(const uint16_t clear, reader.U16());
    entry.clear_bytes = clear;
    LUX_ASSIGN_OR_RETURN(entry.encrypted_bytes, reader.U32());
    info.subsamples.push_back(entry);
  }
  return info;
}

absl::StatusOr<SampleEncryptionBox> ReadSencBody(codec::RecordReader& reader,
                                                 uint32_t flags, bool piff) {
  SampleEncryptionBox box;
  box.has_subsamples = (flags & kSencSubsamples) != 0;
  if (piff && (flags & kPiffOverride) != 0) {
    ProtectionParams params;
    LUX_ASSIGN_OR_RETURN(const uint32_t algorithm, reader.U24());
    params.is_protected = algorithm != 0;
    LUX_ASSIGN_OR_RETURN(params.per_sample_iv_size, reader.U8());
    LUX_RETURN_IF_ERROR(CheckIvSize(params.per_sample_iv_size));
    LUX_RETURN_IF_ERROR(ReadKeyId(reader, params.key_id));
    box.override_params = std::move(params);
  }
  LUX_ASSIGN_OR_RETURN(box.sample_count, reader.U32());
  LUX_ASSIGN_OR_RETURN(box.entries, reader.Take(reader.remaining()));
  return box;
}

}

bool IsProtectedSampleEntry(uint32_t fourcc) {
  return fourcc == kEncv || fourcc == kEnca;
}

absl::StatusOr<TrackProtection> ParseSinf(std::span<const uint8_t> payload) {
  LUX_ASSIGN_OR_RETURN(const std::vector<ChildBox> children,
                       SplitChildren(payload, 6));
  TrackProtection protection;
  LUX_ASSIGN_OR_RETURN(const ChildBox* frma,
                       RequireChild(children, kFrma, "frma"));
  codec::RecordReader frma_reader(frma->payload, "frma");
  LUX_ASSIGN_OR_RETURN(protection.original_format, frma_reader.U32());
  LUX_ASSIGN_OR_RETURN(const ChildBox* schm,
                       RequireChild(children, kSchm, "schm"));
  LUX_ASSIGN_OR_RETURN(protection.scheme_type, ParseSchm(schm->payload));
  if (protection.scheme_type == kCbcs) {
    protection.scheme = penumbra::EncryptionScheme::kCbcs;
  } else if (protection.scheme_type != kCenc) {
    return absl::UnimplementedError(
        absl::StrCat("unsupported protection scheme ", protection.scheme_type));
  }
  LUX_ASSIGN_OR_RETURN(const ChildBox* schi,
                       RequireChild(children, kSchi, "schi"));
  LUX_ASSIGN_OR_RETURN(const std::vector<ChildBox> schi_children,
                       SplitChildren(schi->payload, 7));
  const auto tenc = std::ranges::find(schi_children, kTenc, &ChildBox::type);
  if (tenc == schi_children.end()) {
    return codec::Corrupt("schi has no tenc box");
  }
  LUX_ASSIGN_OR_RETURN(protection.defaults, ParseTenc(tenc->payload));
  return protection;
}

absl::StatusOr<std::vector<ProtectionParams>> ParseSeigGroups(
    std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "sgpd");
  uint8_t version = 0;
  LUX_RETURN_IF_ERROR(ReadVersionAndFlags(reader, version).status());
  LUX_ASSIGN_OR_RETURN(const uint32_t grouping_type, reader.U32());
  if (grouping_type != kSeig) {
    return std::vector<ProtectionParams>{};
  }
  uint32_t default_length = 0;
  if (version == 1) {
    LUX_ASSIGN_OR_RETURN(default_length, reader.U32());
  }
  if (version >= 2) {
    LUX_RETURN_IF_ERROR(reader.Skip(4));
  }
  LUX_ASSIGN_OR_RETURN(const uint32_t count, reader.U32());
  if (count > kMaxSeigEntries) {
    return codec::Corrupt("sgpd has too many seig entries");
  }
  std::vector<ProtectionParams> groups;
  groups.reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    LUX_ASSIGN_OR_RETURN(ProtectionParams params,
                         ReadSeigEntry(reader, version, default_length));
    groups.push_back(std::move(params));
  }
  return groups;
}

absl::StatusOr<std::vector<SampleGroupRun>> ParseSeigRuns(
    std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "sbgp");
  uint8_t version = 0;
  LUX_RETURN_IF_ERROR(ReadVersionAndFlags(reader, version).status());
  LUX_ASSIGN_OR_RETURN(const uint32_t grouping_type, reader.U32());
  if (grouping_type != kSeig) {
    return std::vector<SampleGroupRun>{};
  }
  if (version == 1) {
    LUX_RETURN_IF_ERROR(reader.Skip(4));
  }
  LUX_ASSIGN_OR_RETURN(const uint32_t count, reader.U32());
  if (static_cast<uint64_t>(count) * 8 > reader.remaining()) {
    return codec::Corrupt("sbgp entry count exceeds the box");
  }
  std::vector<SampleGroupRun> runs(count);
  for (SampleGroupRun& run : runs) {
    LUX_ASSIGN_OR_RETURN(run.sample_count, reader.U32());
    LUX_ASSIGN_OR_RETURN(run.description_index, reader.U32());
  }
  return runs;
}

absl::StatusOr<SampleEncryptionBox> ParseSenc(
    std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "senc");
  uint8_t version = 0;
  LUX_ASSIGN_OR_RETURN(const uint32_t flags,
                       ReadVersionAndFlags(reader, version));
  return ReadSencBody(reader, flags, false);
}

bool IsPiffSampleEncryption(std::span<const uint8_t> payload) {
  return payload.size() >= kPiffSencUuid.size() &&
         std::ranges::equal(payload.first(kPiffSencUuid.size()), kPiffSencUuid);
}

absl::StatusOr<SampleEncryptionBox> ParsePiffSenc(
    std::span<const uint8_t> payload) {
  if (!IsPiffSampleEncryption(payload)) {
    return codec::Corrupt("uuid box is not a PIFF sample encryption box");
  }
  codec::RecordReader reader(payload.subspan(kPiffSencUuid.size()),
                             "PIFF senc");
  uint8_t version = 0;
  LUX_ASSIGN_OR_RETURN(const uint32_t flags,
                       ReadVersionAndFlags(reader, version));
  return ReadSencBody(reader, flags, true);
}

absl::StatusOr<std::vector<SampleAuxiliaryInfo>> ReadSampleEncryptionEntries(
    const SampleEncryptionBox& box, std::span<const uint8_t> iv_sizes) {
  if (box.sample_count != iv_sizes.size()) {
    return codec::Corrupt(absl::StrCat("senc has ", box.sample_count,
                                       " entries for ", iv_sizes.size(),
                                       " samples"));
  }
  codec::RecordReader reader(box.entries, "senc entries");
  std::vector<SampleAuxiliaryInfo> entries;
  entries.reserve(iv_sizes.size());
  for (const uint8_t iv_size : iv_sizes) {
    LUX_ASSIGN_OR_RETURN(SampleAuxiliaryInfo entry,
                         ReadAuxEntry(reader, iv_size, box.has_subsamples));
    entries.push_back(std::move(entry));
  }
  return entries;
}

absl::StatusOr<AuxiliaryInfoSizes> ParseSaiz(std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "saiz");
  uint8_t version = 0;
  LUX_ASSIGN_OR_RETURN(const uint32_t flags,
                       ReadVersionAndFlags(reader, version));
  if ((flags & kAuxInfoType) != 0) {
    LUX_RETURN_IF_ERROR(reader.Skip(8));
  }
  AuxiliaryInfoSizes sizes;
  LUX_ASSIGN_OR_RETURN(sizes.default_size, reader.U8());
  LUX_ASSIGN_OR_RETURN(sizes.sample_count, reader.U32());
  if (sizes.default_size == 0) {
    LUX_ASSIGN_OR_RETURN(const std::span<const uint8_t> bytes,
                         reader.Take(sizes.sample_count));
    sizes.sizes.assign(bytes.begin(), bytes.end());
  }
  return sizes;
}

absl::StatusOr<std::vector<uint64_t>> ParseSaio(
    std::span<const uint8_t> payload) {
  codec::RecordReader reader(payload, "saio");
  uint8_t version = 0;
  LUX_ASSIGN_OR_RETURN(const uint32_t flags,
                       ReadVersionAndFlags(reader, version));
  if ((flags & kAuxInfoType) != 0) {
    LUX_RETURN_IF_ERROR(reader.Skip(8));
  }
  LUX_ASSIGN_OR_RETURN(const uint32_t count, reader.U32());
  const size_t width = version == 0 ? 4 : 8;
  if (static_cast<uint64_t>(count) * width > reader.remaining()) {
    return codec::Corrupt("saio entry count exceeds the box");
  }
  std::vector<uint64_t> offsets(count);
  for (uint64_t& offset : offsets) {
    LUX_ASSIGN_OR_RETURN(offset, reader.Unsigned(width));
  }
  return offsets;
}

absl::StatusOr<SampleAuxiliaryInfo> ParseSampleAuxiliaryInfo(
    std::span<const uint8_t> bytes, uint8_t iv_size) {
  codec::RecordReader reader(bytes, "sample auxiliary information");
  return ReadAuxEntry(reader, iv_size, bytes.size() > iv_size);
}

std::shared_ptr<const penumbra::EncryptionInfo> MakeSampleEncryption(
    const TrackProtection& track, const ProtectionParams& params,
    const SampleAuxiliaryInfo& aux) {
  if (!params.is_protected) {
    return nullptr;
  }
  auto info = std::make_shared<penumbra::EncryptionInfo>();
  info->scheme = track.scheme;
  info->key_id = params.key_id;
  info->pattern = params.pattern;
  info->iv = params.per_sample_iv_size == 0 ? params.constant_iv : aux.iv;
  if (track.scheme == penumbra::EncryptionScheme::kCbcs &&
      info->iv.size() == 8) {
    info->iv.resize(16, 0);
  }
  info->subsamples = aux.subsamples;
  return info;
}

}
