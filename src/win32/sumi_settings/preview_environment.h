// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_SETTINGS_PREVIEW_ENVIRONMENT_H_
#define SUMI_WIN32_SETTINGS_PREVIEW_ENVIRONMENT_H_

#include <filesystem>

namespace sumi::settings {

inline constexpr char kPreviewEndpoint[] = "sumi_settings_preview";

// Resolve paths relative to the loaded EXE/DLL, not the process's working
// directory. An empty path means resolution failed.
std::filesystem::path PreviewDirectory();

// Explicitly switch to the preview profile before initializing the existing
// client/server code. Only the server creates this directory.
bool UsePreviewProfile(const std::filesystem::path& directory, bool create);

}  // namespace sumi::settings

#endif  // SUMI_WIN32_SETTINGS_PREVIEW_ENVIRONMENT_H_
