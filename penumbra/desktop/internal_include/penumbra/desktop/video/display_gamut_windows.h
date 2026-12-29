#ifndef PENUMBRA_DESKTOP_VIDEO_DISPLAY_GAMUT_WINDOWS_H_
#define PENUMBRA_DESKTOP_VIDEO_DISPLAY_GAMUT_WINDOWS_H_

#include "penumbra/desktop/video/display_gamut.h"
#include "penumbra/desktop/video/overlay_frame.h"

struct DXGI_OUTPUT_DESC1;

namespace penumbra::desktop {

[[nodiscard]] DisplayPrimaries PrimariesOfOutput(
    const DXGI_OUTPUT_DESC1& output);

[[nodiscard]] OverlayGamut ReadWindowsDisplayGamut(void* window_handle);

}

#endif
