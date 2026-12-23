#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <vector>

#include "lottie_import.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size == 0 || size > lux::theme_tool::kMaxLottieBytes) {
    return 0;
  }
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const umbra::theme::Contract& contract = umbra::theme::EmbeddedContract();
  auto slot = contract.animation_slots.begin();
  std::advance(slot, static_cast<std::uint8_t>(input.front()) %
                         contract.animation_slots.size());
  const lux::theme_tool::LottieOptions options{
      .slot = slot->first,
      .colours = {{"#ff0000", "{color.accent.played}"},
                  {"#0000ff", "{color.text.primary}"}}};
  lux::theme_tool::LottieImport result;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  static_cast<void>(lux::theme_tool::ImportLottie(
      input.substr(1), "fuzz.json", options, contract, result, diagnostics));
  return 0;
}
