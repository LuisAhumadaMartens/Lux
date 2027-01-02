#ifndef LUX_TEST_ANTUMBRA_DESKTOP_UI_THEME_CAPTION_APPEARANCE_H_
#define LUX_TEST_ANTUMBRA_DESKTOP_UI_THEME_CAPTION_APPEARANCE_H_

#include <gtest/gtest.h>

#include <string_view>

#include "penumbra/interface/port_types.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui::testing {

inline umbra::text::CaptionAppearance ThemeCaptionAppearance(
    std::string_view theme_settings,
    const penumbra::CaptionDefaults& device = {}) {
  umbra::settings::Store store(umbra::settings::GetRegistry(),
                               umbra::settings::Platform::kLinux);
  EXPECT_TRUE(store.ReplaceThemeJson(theme_settings).ok());
  const umbra::text::CaptionStyleStore styles;
  return umbra::text::ResolveCaptionAppearance(store.TakeSnapshot(), styles,
                                               device);
}

}

#endif
