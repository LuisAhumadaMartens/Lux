#ifndef PENUMBRA_DESKTOP_VIDEO_DISPLAY_GAMUT_H_
#define PENUMBRA_DESKTOP_VIDEO_DISPLAY_GAMUT_H_

#include "penumbra/desktop/video/overlay_frame.h"

namespace penumbra::desktop {

struct Chromaticity {
  double x = 0;
  double y = 0;
};

struct DisplayPrimaries {
  Chromaticity red;
  Chromaticity green;
  Chromaticity blue;
};

[[nodiscard]] OverlayGamut ClassifyDisplayPrimaries(
    const DisplayPrimaries& display);

}

#endif
