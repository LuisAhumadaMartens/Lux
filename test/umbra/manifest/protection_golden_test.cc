#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/pssh.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/protection.h"

namespace umbra::manifest {
namespace {

std::string ReadFixture(std::string_view name) {
  std::ifstream file(std::string(LUX_MANIFEST_FIXTURE_DIR) + "/protection/" +
                     std::string(name));
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::string Hex(std::span<const std::uint8_t> bytes) {
  return absl::BytesToHexString(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string Quoted(std::string_view text) {
  std::string quoted = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      quoted.push_back('\\');
    }
    quoted.push_back(c);
  }
  quoted.push_back('"');
  return quoted;
}

std::string SystemName(const SystemId& id) {
  if (id == kWidevineSystemId) {
    return "widevine";
  }
  if (id == kPlayReadySystemId) {
    return "playready";
  }
  if (id == kFairPlaySystemId) {
    return "fairplay";
  }
  if (id == kCommonSystemId) {
    return "common";
  }
  if (id == kClearKeySystemId) {
    return "clearkey";
  }
  return Hex(id);
}

std::string RenderInitData(const InitData& init_data) {
  std::string text =
      absl::StrCat(R"({"system":)", Quoted(SystemName(init_data.system_id)));
  if (ProtectionHeaderSystemId(init_data.data).has_value()) {
    const std::size_t header =
        init_data.data[0] == 0 && init_data.data[1] == 0 &&
                init_data.data[2] == 0 && init_data.data[3] == 1
            ? 16
            : 8;
    const auto parsed = codec::ParseProtectionSystemHeader(
        std::span(init_data.data).subspan(header));
    std::vector<std::string> key_ids;
    for (const auto& key_id : parsed->key_ids) {
      key_ids.push_back(Quoted(Hex(key_id)));
    }
    absl::StrAppend(&text, R"(,"pssh_version":)", parsed->version,
                    R"(,"key_ids":[)", absl::StrJoin(key_ids, ","),
                    R"(],"data_bytes":)", parsed->data.size());
  }
  absl::StrAppend(&text, R"(,"base64":)",
                  Quoted(absl::Base64Escape(std::string_view(
                      reinterpret_cast<const char*>(init_data.data.data()),
                      init_data.data.size()))),
                  "}");
  return text;
}

std::string RenderProtection(const std::optional<ProtectionInfo>& protection) {
  if (!protection.has_value()) {
    return "null";
  }
  std::vector<std::string> systems;
  for (const SystemId& id : protection->system_ids) {
    systems.push_back(Quoted(SystemName(id)));
  }
  std::vector<std::string> init_data;
  for (const InitData& entry : protection->init_data) {
    init_data.push_back(RenderInitData(entry));
  }
  return absl::StrCat(
      R"({"scheme":)",
      Quoted(protection->scheme == penumbra::EncryptionScheme::kCbcs ? "cbcs"
                                                                     : "cenc"),
      R"(,"default_key_id":)",
      protection->default_key_id.has_value()
          ? Quoted(Hex(*protection->default_key_id))
          : "null",
      R"(,"key_uri":)",
      protection->key_uri.has_value() ? Quoted(*protection->key_uri) : "null",
      R"(,"systems":[)", absl::StrJoin(systems, ","), "],\n\"init_data\":[\n",
      absl::StrJoin(init_data, ",\n"), "\n]}");
}

std::string RenderDash(std::string_view xml) {
  const auto parsed = ParseDashMpd(xml);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  if (!parsed.ok()) {
    return {};
  }
  std::vector<std::string> sets;
  for (const auto& period : parsed->periods) {
    for (const auto& set : period->switching_sets) {
      sets.push_back(absl::StrCat(
          R"({"period":)", Quoted(period->id.Value()), R"(,"type":)",
          Quoted(penumbra::StreamTypeName(set->type)), R"(,"protection":)",
          RenderProtection(set->protection), "}"));
    }
  }
  return absl::StrCat("{\"switching_sets\":[\n", absl::StrJoin(sets, ",\n"),
                      "\n]}\n");
}

std::string RenderHlsMultivariant(std::string_view text) {
  const auto parsed = ParseHlsPlaylist(text);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  if (!parsed.ok() || !parsed->hls.has_value()) {
    return {};
  }
  return absl::StrCat(
      "{\"session_keys\":",
      RenderProtection(ProtectionFromHlsKeys(parsed->hls->session_keys)),
      "}\n");
}

std::string RenderHlsMedia(std::string_view text) {
  const auto parsed = ParseHlsMediaPlaylist(text);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  if (!parsed.ok()) {
    return {};
  }
  return absl::StrCat(
      "{\"segment_keys\":",
      RenderProtection(ProtectionFromHlsKeys(parsed->index->KeyReferences())),
      "}\n");
}

std::string Render(const std::string& name) {
  const std::string text = ReadFixture(name);
  if (name.ends_with(".mpd")) {
    return RenderDash(text);
  }
  if (name.ends_with("_master.m3u8")) {
    return RenderHlsMultivariant(text);
  }
  return RenderHlsMedia(text);
}

class ProtectionGoldenTest : public ::testing::TestWithParam<const char*> {};

TEST_P(ProtectionGoldenTest, NormalisedProtectionMatchesGoldenJson) {
  const std::string name = GetParam();
  EXPECT_EQ(Render(name), ReadFixture(name + ".protection.json"));
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProtectionGoldenTest,
                         ::testing::Values("shaka_cenc.mpd", "shaka_cbcs.mpd",
                                           "shaka_cenc_master.m3u8",
                                           "shaka_cbcs_master.m3u8",
                                           "shaka_cenc_video.m3u8",
                                           "shaka_cbcs_video.m3u8",
                                           "axinom_multidrm_multiperiod.mpd",
                                           "dashif_clearkey.mpd"));

}
}
