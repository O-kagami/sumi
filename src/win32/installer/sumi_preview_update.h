// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_INSTALLER_PREVIEW_UPDATE_H_
#define SUMI_WIN32_INSTALLER_PREVIEW_UPDATE_H_

#include <filesystem>
#include <string>
#include <string_view>

#include <windows.h>

namespace sumi::preview {

inline constexpr wchar_t kTipName[] = L"sumi_tip64arm.dll";
inline constexpr wchar_t kRegistrarName[] = L"sumi_ime_registration.exe";
inline constexpr wchar_t kLegacyDirectory[] = L"Sumi IME Preview";
inline constexpr wchar_t kReleaseDirectory[] = L"Sumi IME Preview Releases";

enum class TreeState { kMissing, kIdle, kBusy, kUnsafe };

// Returns a generation only for a canonical Sumi TIP: "legacy" for the
// flat trial, or a three-part MSI version for the versioned installation.
std::wstring GenerationOfTip(const std::filesystem::path& program_files,
                             const std::filesystem::path& tip);
std::filesystem::path DirectoryOfGeneration(
    const std::filesystem::path& program_files, std::wstring_view generation);
bool SamePath(std::wstring_view first, std::wstring_view second);

// These checks never follow a junction/symlink into a different tree.
bool IsPlainInstallPath(const std::filesystem::path& directory);
TreeState InspectRuntimeTree(const std::filesystem::path& directory);
bool DeleteIdleRuntimeTree(const std::filesystem::path& directory);

// Blocks only Sumi-targeted pending replacements, not other Windows updates.
bool HasPendingSumiFileOperation(const std::filesystem::path& program_files);

bool QueueRetiredGeneration(std::wstring_view generation);
bool SweepRetiredGenerations(const std::filesystem::path& program_files,
                             std::wstring_view active_generation);
bool HasBusyRetiredGeneration(const std::filesystem::path& program_files);

// The maintenance task exists only while there are retired files to retry.
// Its executable is the registrar in the active, validated release.
HRESULT UpdateCleanupTask(const std::filesystem::path& active_registrar);
void DeleteCleanupTask();

// Runs in the interactive user's context, without starting a process or
// stopping an app hosting the TIP. The old and new TIP use the same IPC
// protocol and the same user data, with a single conversion server.
void RetireRuntimeForUser(const std::filesystem::path& old_directory);

}  // namespace sumi::preview
#endif  // SUMI_WIN32_INSTALLER_PREVIEW_UPDATE_H_
