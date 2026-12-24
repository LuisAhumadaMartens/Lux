#ifndef PENUMBRA_APPLE_SYSTEM_CAPTION_APPEARANCE_H_
#define PENUMBRA_APPLE_SYSTEM_CAPTION_APPEARANCE_H_

#import <CoreGraphics/CoreGraphics.h>
#import <MediaAccessibility/MediaAccessibility.h>

#include <functional>
#include <memory>

#include "penumbra/apple/caption_preferences.h"

namespace penumbra::apple {

struct CaptionAppearanceApi {
  using Scalar = std::function<CGFloat(MACaptionAppearanceBehavior*)>;
  using Color = std::function<CGColorRef(MACaptionAppearanceBehavior*)>;
  using Edge = std::function<MACaptionAppearanceTextEdgeStyle(MACaptionAppearanceBehavior*)>;

  Scalar size;
  Color foreground;
  Scalar foreground_opacity;
  Color background;
  Scalar background_opacity;
  Color window;
  Scalar window_opacity;
  Edge edge;
};

[[nodiscard]] CaptionAppearanceApi SystemCaptionAppearanceApi();

[[nodiscard]] std::shared_ptr<CaptionDisplaySource> MakeSystemCaptionDisplaySource(
    CaptionAppearanceApi api);

}

#endif
