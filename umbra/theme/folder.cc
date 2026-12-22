#include "umbra/theme/folder.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

std::filesystem::path FolderRoot(std::filesystem::path root) {
  while (root.has_relative_path() && root.has_parent_path() &&
         (root.filename().empty() || root.filename() == ".")) {
    root = root.parent_path();
  }
  return root;
}

bool IsThemeDirectory(const std::string& name) {
  return name == "tokens" || name == "icons" || name == "decorations" ||
         name == "fonts";
}

bool ReadFile(const std::filesystem::path& path, size_t size,
              std::string& content) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return false;
  }
  content.resize(size + 1);
  stream.read(content.data(), static_cast<std::streamsize>(content.size()));
  if (stream.bad()) {
    return false;
  }
  content.resize(static_cast<size_t>(stream.gcount()));
  return content.size() == size;
}

}

std::optional<ThemeFiles> ReadFolder(const std::filesystem::path& folder,
                                     std::vector<Diagnostic>& diagnostics) {
  std::error_code error;
  const auto root = FolderRoot(folder);
  const auto root_status = std::filesystem::symlink_status(root, error);
  if (std::filesystem::is_symlink(root_status)) {
    Report(diagnostics, Severity::kError, "theme.path.symlink", "", "",
           "the theme folder cannot be a symbolic link");
    return std::nullopt;
  }
  if (error || !std::filesystem::is_directory(root_status)) {
    Report(diagnostics, Severity::kError, "theme.folder.missing", "", "",
           "the theme folder does not exist");
    return std::nullopt;
  }
  ThemeFiles files;
  size_t budget = kMaxTotalBytes + kMaxFontBytes;
  size_t count = 0;
  std::filesystem::recursive_directory_iterator iterator(
      root, std::filesystem::directory_options::none, error);
  const std::filesystem::recursive_directory_iterator end;
  for (; !error && iterator != end; iterator.increment(error)) {
    const std::filesystem::directory_entry& entry = *iterator;
    std::error_code status_error;
    const std::filesystem::file_status status =
        entry.symlink_status(status_error);
    const std::filesystem::path relative =
        entry.path().lexically_relative(root);
    const std::string name = relative.generic_string();
    if (status_error) {
      Report(diagnostics, Severity::kError, "theme.folder.read", name, "",
             "the entry cannot be read");
      return std::nullopt;
    }
    if (std::filesystem::is_symlink(status)) {
      Report(diagnostics, Severity::kError, "theme.path.symlink", name, "",
             "a theme folder cannot hold a symbolic link");
      return std::nullopt;
    }
    if (std::filesystem::is_directory(status)) {
      if (!IsThemeDirectory(name)) {
        Report(diagnostics, Severity::kError, "theme.path.directory", name, "",
               "unexpected directory in the theme folder");
        return std::nullopt;
      }
      continue;
    }
    if (!std::filesystem::is_regular_file(status)) {
      Report(diagnostics, Severity::kError, "theme.path.special", name, "",
             "a theme folder holds regular files only");
      return std::nullopt;
    }
    if (++count > kMaxFiles) {
      Report(diagnostics, Severity::kError, "theme.limit.files", "", "",
             absl::StrCat("a theme has at most ", kMaxFiles, " files"));
      return std::nullopt;
    }
    const std::uintmax_t size = entry.file_size(status_error);
    if (status_error || size > budget) {
      Report(diagnostics, Severity::kError, "theme.limit.size", name, "",
             "the file is larger than a theme may be");
      return std::nullopt;
    }
    budget -= static_cast<size_t>(size);
    std::string content;
    if (!ReadFile(entry.path(), static_cast<size_t>(size), content)) {
      Report(diagnostics, Severity::kError, "theme.folder.read", name, "",
             "the file cannot be read");
      return std::nullopt;
    }
    files.emplace(name, std::move(content));
  }
  if (error) {
    Report(diagnostics, Severity::kError, "theme.folder.read", "", "",
           "the folder cannot be listed");
    return std::nullopt;
  }
  if (!CheckFiles(files, diagnostics)) {
    return std::nullopt;
  }
  return files;
}

}
