// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_SETTINGS_PREVIEW_PATHS_H_
#define SUMI_WIN32_SETTINGS_PREVIEW_PATHS_H_

#include <windows.h>

#include <array>
#include <filesystem>

namespace sumi::settings {

inline constexpr wchar_t kPreviewServerName[] =
    L"sumi_settings_preview_server.exe";

inline std::filesystem::path ModuleDirectory(HMODULE module) {
  std::array<wchar_t, 32768> path;
  const DWORD length =
      ::GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
  if (length == 0 || length >= path.size()) {
    return {};
  }
  return std::filesystem::path(path.data(), path.data() + length).parent_path();
}

}  // namespace sumi::settings

#endif  // SUMI_WIN32_SETTINGS_PREVIEW_PATHS_H_
