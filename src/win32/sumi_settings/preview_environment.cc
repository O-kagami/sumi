// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/sumi_settings/preview_environment.h"

#include <windows.h>

#include <filesystem>
#include <string>
#include <system_error>

#include "base/system_util.h"
#include "base/win32/wide_char.h"
#include "win32/sumi_settings/preview_paths.h"

namespace sumi::settings {

std::filesystem::path PreviewDirectory() {
  HMODULE module = nullptr;
  if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&PreviewDirectory),
                           &module)) {
    return {};
  }
  return ModuleDirectory(module);
}

bool UsePreviewProfile(const std::filesystem::path& directory, bool create) {
  if (!directory.is_absolute()) {
    return false;
  }
  const auto profile = directory / L"preview-profile";
  if (create) {
    std::error_code error;
    std::filesystem::create_directory(profile, error);
    if (error) {
      return false;
    }
  }
  const DWORD attributes = ::GetFileAttributesW(profile.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES ||
      (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
      (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    return false;
  }
  std::string path = mozc::win32::WideToUtf8(profile.native());
  if (path.empty()) {
    return false;
  }
  mozc::SystemUtil::SetUserProfileDirectory(path);
  return true;
}

}  // namespace sumi::settings
