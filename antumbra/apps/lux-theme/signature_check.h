#ifndef LUX_THEME_TOOL_SIGNATURE_CHECK_H_
#define LUX_THEME_TOOL_SIGNATURE_CHECK_H_

#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/theme_files.h"

namespace lux::theme_tool {

struct SignatureCheck {
  bool verified = false;
  std::string state;
  std::string identity;
  std::string publisher;
  std::string reason;
  std::string signed_at;
};

[[nodiscard]] SignatureCheck CheckSignature(
    std::string_view bundle, std::string_view signature,
    std::string_view trust_snapshot, penumbra::CryptoProvider& crypto,
    std::vector<umbra::theme::Diagnostic>& diagnostics);

}

#endif
