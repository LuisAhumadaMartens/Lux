#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "tools/path_validation.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/theme_files.h"

namespace {

std::optional<std::string> Pack(const std::filesystem::path& folder) {
  std::vector<umbra::theme::Diagnostic> diagnostics;
  std::optional<umbra::theme::ThemeFiles> files =
      umbra::theme::ReadFolder(folder, diagnostics);
  if (files.has_value() &&
      umbra::theme::NormaliseSvgFiles(*files, diagnostics)) {
    std::optional<std::string> bundle =
        umbra::theme::PackBundle(*files, diagnostics);
    if (bundle.has_value() &&
        umbra::theme::UnpackBundle(*bundle, diagnostics).has_value()) {
      return bundle;
    }
  }
  for (const umbra::theme::Diagnostic& diagnostic : diagnostics) {
    std::cerr << folder.string() << ": " << diagnostic.rule << ' '
              << diagnostic.file << ": " << diagnostic.message << '\n';
  }
  return std::nullopt;
}

bool Write(const std::filesystem::path& path, const std::string& contents) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << contents;
  file.close();
  return !file.fail();
}

}

int main(int argc, char** argv) {
  try {
    const std::span<char*> arguments(argv, static_cast<std::size_t>(argc));
    if (arguments.size() < 3) {
      std::cerr << "Usage: theme_bundle_seed_packer <themes> <name>...\n";
      return 2;
    }
    const std::filesystem::path themes = arguments[1];
    for (const char* argument : arguments.subspan(2)) {
      const std::filesystem::path name = lux::tools::ValidateName(argument);
      const std::filesystem::path folder =
          lux::tools::ValidatePath(themes / name, false, themes);
      const std::optional<std::string> bundle = Pack(folder);
      if (!bundle.has_value() ||
          !Write(lux::tools::ValidatePath(name.string() + ".seed", true),
                 *bundle)) {
        std::cerr << "Could not pack " << folder.string() << '\n';
        return 1;
      }
    }
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  } catch (...) {
    return 1;
  }
}
