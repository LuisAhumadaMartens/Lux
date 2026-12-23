#ifndef LUX_THEME_TOOL_THEME_TOOL_H_
#define LUX_THEME_TOOL_THEME_TOOL_H_

#include <ostream>
#include <span>
#include <string_view>

#include "penumbra/interface/crypto_provider.h"

namespace lux::theme_tool {

inline constexpr int kExitOk = 0;
inline constexpr int kExitRejected = 1;
inline constexpr int kExitUsage = 2;

struct Environment {
  std::ostream* out;
  std::ostream* err;
  penumbra::CryptoProvider* crypto;
};

int Run(std::span<const std::string_view> args, const Environment& env);

}

#endif
