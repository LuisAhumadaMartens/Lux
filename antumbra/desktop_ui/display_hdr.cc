#include "lux/desktop_ui/display_hdr.h"

#include "penumbra/desktop/video/presenter.h"

namespace lux::desktop_ui {

bool DisplayShowsHdr(
    const penumbra::desktop::PresenterCapabilities& capabilities) {
  return !capabilities.offscreen &&
         (capabilities.hdr10_output || capabilities.extended_linear_output);
}

}
