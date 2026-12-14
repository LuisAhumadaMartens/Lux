#ifndef TEST_UMBRA_DEMUX_FLV_BUILDER_H_
#define TEST_UMBRA_DEMUX_FLV_BUILDER_H_

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "mp4_builder.h"

namespace umbra::demux::test::flv {

Bytes Header(bool video, bool audio);
Bytes Tag(uint8_t type, uint32_t timestamp, const Bytes& payload);
Bytes AvcSequence(uint32_t timestamp, const Bytes& avcc);
Bytes AvcFrame(uint32_t timestamp, bool key, int32_t composition,
               const Bytes& data);
Bytes AacSequence(uint32_t timestamp, const Bytes& asc);
Bytes AacFrame(uint32_t timestamp, const Bytes& data);
Bytes Mp3Frame(uint32_t timestamp, const Bytes& data);
Bytes ExVideoSequence(uint32_t timestamp, std::string_view fourcc,
                      const Bytes& record);
Bytes ExVideoFrame(uint32_t timestamp, std::string_view fourcc, bool key,
                   uint8_t packet_type, int32_t composition, const Bytes& data);
Bytes ExAudioSequence(uint32_t timestamp, std::string_view fourcc,
                      const Bytes& record);
Bytes ExAudioFrame(uint32_t timestamp, std::string_view fourcc,
                   const Bytes& data);
Bytes RawVideoTag(uint32_t timestamp, const Bytes& payload);
Bytes RawAudioTag(uint32_t timestamp, const Bytes& payload);

Bytes AmfString(std::string_view text);
Bytes AmfNumber(double value);
Bytes AmfStrictArray(const std::vector<double>& values);
Bytes AmfObject(const std::vector<std::pair<std::string_view, Bytes>>& members);
Bytes AmfEcmaArray(
    const std::vector<std::pair<std::string_view, Bytes>>& members);
Bytes OnMetaData(const Bytes& value);
Bytes ScriptTag(uint32_t timestamp, const Bytes& payload);

Bytes Concat(const std::vector<Bytes>& parts);
Bytes ValidMp3Frame();
Bytes AvcConfigRecord();
Bytes AacConfigRecord();

}

#endif
