#ifndef LUX_DESKTOP_UI_DISPLAY_HDR_H_
#define LUX_DESKTOP_UI_DISPLAY_HDR_H_

#include "penumbra/desktop/video/presenter.h"

namespace lux::desktop_ui {

[[nodiscard]] bool DisplayShowsHdr(
    const penumbra::desktop::PresenterCapabilities& capabilities);

}

#endif
