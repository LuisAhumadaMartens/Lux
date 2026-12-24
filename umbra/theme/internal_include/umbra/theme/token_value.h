#ifndef UMBRA_THEME_TOKEN_VALUE_H_
#define UMBRA_THEME_TOKEN_VALUE_H_

#include "umbra/base/json.h"

namespace umbra::theme {

[[nodiscard]] double PixelsOf(const base::JsonValue* value);

[[nodiscard]] double MillisecondsOf(const base::JsonValue* value);

}

#endif
