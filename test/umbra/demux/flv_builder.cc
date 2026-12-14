#include "flv_builder.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "../codec/fixtures.h"
#include "mp4_builder.h"

namespace umbra::demux::test::flv {
namespace {

void PutU24(Bytes& bytes, uint32_t value) {
  bytes.push_back(static_cast<uint8_t>(value >> 16U));
  bytes.push_back(static_cast<uint8_t>(value >> 8U));
  bytes.push_back(static_cast<uint8_t>(value));
}

void PutU32(Bytes& bytes, uint32_t value) {
  bytes.push_back(static_cast<uint8_t>(value >> 24U));
  PutU24(bytes, value);
}

void PutText(Bytes& bytes, std::string_view text) {
  bytes.insert(bytes.end(), text.begin(), text.end());
}

Bytes Members(const std::vector<std::pair<std::string_view, Bytes>>& members) {
  Bytes bytes;
  for (const auto& [name, value] : members) {
    bytes.push_back(static_cast<uint8_t>(name.size() >> 8U));
    bytes.push_back(static_cast<uint8_t>(name.size()));
    PutText(bytes, name);
    bytes.insert(bytes.end(), value.begin(), value.end());
  }
  bytes.insert(bytes.end(), {0, 0, 9});
  return bytes;
}

}

Bytes Header(bool video, bool audio) {
  Bytes bytes = {'F', 'L', 'V', 1};
  bytes.push_back(static_cast<uint8_t>((video ? 1U : 0U) | (audio ? 4U : 0U)));
  PutU32(bytes, 9);
  PutU32(bytes, 0);
  return bytes;
}

Bytes Tag(uint8_t type, uint32_t timestamp, const Bytes& payload) {
  Bytes bytes = {type};
  PutU24(bytes, static_cast<uint32_t>(payload.size()));
  PutU24(bytes, timestamp & 0xffffffU);
  bytes.push_back(static_cast<uint8_t>(timestamp >> 24U));
  PutU24(bytes, 0);
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  PutU32(bytes, static_cast<uint32_t>(payload.size() + 11));
  return bytes;
}

Bytes RawVideoTag(uint32_t timestamp, const Bytes& payload) {
  return Tag(9, timestamp, payload);
}

Bytes RawAudioTag(uint32_t timestamp, const Bytes& payload) {
  return Tag(8, timestamp, payload);
}

Bytes AvcSequence(uint32_t timestamp, const Bytes& avcc) {
  Bytes payload = {0x17, 0, 0, 0, 0};
  payload.insert(payload.end(), avcc.begin(), avcc.end());
  return RawVideoTag(timestamp, payload);
}

Bytes AvcFrame(uint32_t timestamp, bool key, int32_t composition,
               const Bytes& data) {
  Bytes payload = {static_cast<uint8_t>(key ? 0x17 : 0x27), 1};
  PutU24(payload, static_cast<uint32_t>(composition) & 0xffffffU);
  payload.insert(payload.end(), data.begin(), data.end());
  return RawVideoTag(timestamp, payload);
}

Bytes AacSequence(uint32_t timestamp, const Bytes& asc) {
  Bytes payload = {0xaf, 0};
  payload.insert(payload.end(), asc.begin(), asc.end());
  return RawAudioTag(timestamp, payload);
}

Bytes AacFrame(uint32_t timestamp, const Bytes& data) {
  Bytes payload = {0xaf, 1};
  payload.insert(payload.end(), data.begin(), data.end());
  return RawAudioTag(timestamp, payload);
}

Bytes Mp3Frame(uint32_t timestamp, const Bytes& data) {
  Bytes payload = {0x2f};
  payload.insert(payload.end(), data.begin(), data.end());
  return RawAudioTag(timestamp, payload);
}

Bytes ExVideoSequence(uint32_t timestamp, std::string_view fourcc,
                      const Bytes& record) {
  Bytes payload = {0x90};
  PutText(payload, fourcc);
  payload.insert(payload.end(), record.begin(), record.end());
  return RawVideoTag(timestamp, payload);
}

Bytes ExVideoFrame(uint32_t timestamp, std::string_view fourcc, bool key,
                   uint8_t packet_type, int32_t composition,
                   const Bytes& data) {
  Bytes payload = {
      static_cast<uint8_t>(0x80U | ((key ? 1U : 2U) << 4U) | packet_type)};
  PutText(payload, fourcc);
  if (packet_type == 1 && (fourcc == "avc1" || fourcc == "hvc1")) {
    PutU24(payload, static_cast<uint32_t>(composition) & 0xffffffU);
  }
  payload.insert(payload.end(), data.begin(), data.end());
  return RawVideoTag(timestamp, payload);
}

Bytes ExAudioSequence(uint32_t timestamp, std::string_view fourcc,
                      const Bytes& record) {
  Bytes payload = {0x90};
  PutText(payload, fourcc);
  payload.insert(payload.end(), record.begin(), record.end());
  return RawAudioTag(timestamp, payload);
}

Bytes ExAudioFrame(uint32_t timestamp, std::string_view fourcc,
                   const Bytes& data) {
  Bytes payload = {0x91};
  PutText(payload, fourcc);
  payload.insert(payload.end(), data.begin(), data.end());
  return RawAudioTag(timestamp, payload);
}

Bytes AmfString(std::string_view text) {
  Bytes bytes = {2, static_cast<uint8_t>(text.size() >> 8U),
                 static_cast<uint8_t>(text.size())};
  PutText(bytes, text);
  return bytes;
}

Bytes AmfNumber(double value) {
  Bytes bytes = {0};
  const auto bits = std::bit_cast<uint64_t>(value);
  for (int shift = 56; shift >= 0; shift -= 8) {
    bytes.push_back(static_cast<uint8_t>(bits >> static_cast<unsigned>(shift)));
  }
  return bytes;
}

Bytes AmfStrictArray(const std::vector<double>& values) {
  Bytes bytes = {10};
  PutU32(bytes, static_cast<uint32_t>(values.size()));
  for (const double value : values) {
    const Bytes number = AmfNumber(value);
    bytes.insert(bytes.end(), number.begin(), number.end());
  }
  return bytes;
}

Bytes AmfObject(
    const std::vector<std::pair<std::string_view, Bytes>>& members) {
  Bytes bytes = {3};
  const Bytes body = Members(members);
  bytes.insert(bytes.end(), body.begin(), body.end());
  return bytes;
}

Bytes AmfEcmaArray(
    const std::vector<std::pair<std::string_view, Bytes>>& members) {
  Bytes bytes = {8};
  PutU32(bytes, static_cast<uint32_t>(members.size()));
  const Bytes body = Members(members);
  bytes.insert(bytes.end(), body.begin(), body.end());
  return bytes;
}

Bytes OnMetaData(const Bytes& value) {
  Bytes bytes = AmfString("onMetaData");
  bytes.insert(bytes.end(), value.begin(), value.end());
  return bytes;
}

Bytes ScriptTag(uint32_t timestamp, const Bytes& payload) {
  return Tag(18, timestamp, payload);
}

Bytes Concat(const std::vector<Bytes>& parts) {
  Bytes bytes;
  for (const Bytes& part : parts) {
    bytes.insert(bytes.end(), part.begin(), part.end());
  }
  return bytes;
}

Bytes ValidMp3Frame() {
  Bytes frame(417, 0);
  frame[0] = 0xff;
  frame[1] = 0xfb;
  frame[2] = 0x90;
  frame[3] = 0x64;
  return frame;
}

Bytes AvcConfigRecord() { return FromHex(codec::test_data::kAvcC1080); }

Bytes AacConfigRecord() { return {0x11, 0x90}; }

}
