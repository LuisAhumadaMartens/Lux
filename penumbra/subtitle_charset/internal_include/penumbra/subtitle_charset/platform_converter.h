#ifndef PENUMBRA_SUBTITLE_CHARSET_PLATFORM_CONVERTER_H_
#define PENUMBRA_SUBTITLE_CHARSET_PLATFORM_CONVERTER_H_

#include <memory>

#include "penumbra/interface/subtitle_charset.h"

namespace penumbra {

[[nodiscard]] std::shared_ptr<const SubtitleCharsetConverter>
CreatePlatformSubtitleCharsetConverter();

}

#endif
