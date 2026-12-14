#ifndef PENUMBRA_WEB_MSE_MP4_FRAGMENT_MUXER_H_
#define PENUMBRA_WEB_MSE_MP4_FRAGMENT_MUXER_H_

#include <memory>
#include <string>

#include "penumbra/interface/stream_info.h"
#include "penumbra/web/mse/fragment_muxer.h"

namespace penumbra::web {

[[nodiscard]] std::shared_ptr<FragmentMuxerFactory>
CreateMp4FragmentMuxerFactory();

[[nodiscard]] std::string Mp4MimeType(const StreamInfo& stream);

}

#endif
