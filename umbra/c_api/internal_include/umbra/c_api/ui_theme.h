#ifndef UMBRA_C_API_UI_THEME_H_
#define UMBRA_C_API_UI_THEME_H_

#include <memory>

#include "umbra/c_api/c_api.h"
#include "umbra/theme/projection.h"

namespace umbra::c_api::internal {

[[nodiscard]] lux_status AttachUiTheme(lux_ui_handle ui,
                                       std::unique_ptr<theme::ThemeFeed> feed);

}

#endif
