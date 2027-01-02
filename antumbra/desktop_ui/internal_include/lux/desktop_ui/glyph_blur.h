#ifndef LUX_DESKTOP_UI_GLYPH_BLUR_H_
#define LUX_DESKTOP_UI_GLYPH_BLUR_H_

#include "lux/desktop_ui/font_face.h"

namespace lux::desktop_ui {

inline constexpr float kMaxGlyphBlurSigma = 64.0F;

[[nodiscard]] int GlyphBlurReach(float sigma);

[[nodiscard]] GlyphBitmap BlurGlyph(const GlyphBitmap& bitmap, float sigma);

}

#endif
