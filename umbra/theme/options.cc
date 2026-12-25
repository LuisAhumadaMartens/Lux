#include "umbra/theme/options.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "umbra/theme/theme_files.h"

namespace umbra::theme {

bool ChooseOptions(const OptionDeclarations& declared,
                   std::span<const std::string> entries,
                   std::map<std::string, std::string>& chosen,
                   std::vector<Diagnostic>& diagnostics) {
  bool accepted = true;
  const auto reject = [&accepted, &diagnostics](std::string rule,
                                                std::string member,
                                                std::string message) {
    accepted = false;
    Report(diagnostics, Severity::kError, std::move(rule), "",
           std::move(member), std::move(message));
  };
  std::map<std::string, std::string> given;
  std::set<std::string> repeated;
  for (const std::string& entry : entries) {
    const size_t split = entry.find('=');
    if (split == std::string::npos || split == 0) {
      reject("theme.option.entry", entry,
             "the option entry \"" + entry + "\" is not name=value");
      continue;
    }
    const std::string name = entry.substr(0, split);
    if (!given.emplace(name, entry.substr(split + 1)).second) {
      repeated.insert(name);
    }
  }
  for (const auto& [name, option] : declared) {
    if (repeated.contains(name)) {
      reject("theme.option.duplicate", name,
             "the option " + name + " is given more than once");
      continue;
    }
    const auto value = given.find(name);
    if (value == given.end()) {
      chosen[name] = option.default_value;
    } else if (std::ranges::find(option.values, value->second) !=
               option.values.end()) {
      chosen[name] = value->second;
    } else {
      reject("theme.option.value", name,
             "\"" + value->second + "\" is not a value of the option " + name);
    }
  }
  return accepted;
}

}
