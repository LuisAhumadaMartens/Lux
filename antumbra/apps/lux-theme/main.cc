#include <cstddef>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

#include "penumbra/desktop/openssl_crypto_provider.h"
#include "theme_tool.h"

int main(int argc, char** argv) {
  std::vector<std::string_view> args;
  const std::span<char*> arguments(argv, static_cast<size_t>(argc));
  for (const char* argument : arguments.subspan(1)) {
    args.emplace_back(argument);
  }
  penumbra::desktop::OpenSslCryptoProvider crypto;
  return lux::theme_tool::Run(
      args, lux::theme_tool::Environment{
                .out = &std::cout, .err = &std::cerr, .crypto = &crypto});
}
