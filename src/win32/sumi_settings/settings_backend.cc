// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/sumi_settings/settings_backend.h"

#include <windows.h>

#include <objbase.h>
#include <wil/resource.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/time/time.h"
#include "base/hash.h"
#include "client/client.h"
#include "config/sumi_font_catalog.h"
#include "config/sumi_input_modes.h"
#include "config/sumi_mode_icon_size.h"
#include "config/sumi_underline_level.h"
#include "protocol/config.pb.h"
#include "win32/sumi_settings/dictionary_backend.h"

#if defined(SUMI_IME_PREVIEW)
#include <msctf.h>
#include <wil/com.h>

#include "base/win32/scoped_com.h"
#include "win32/base/sumi_diagnostic_log.h"
#include "win32/base/sumi_mode_icon_notification.h"
#include "win32/base/tsf_profile.h"
#else
#include <filesystem>
#include <memory>
#include <utility>

#include "absl/strings/string_view.h"
#include "base/win32/wide_char.h"
#include "ipc/ipc.h"
#include "win32/sumi_settings/preview_environment.h"
#include "win32/sumi_settings/preview_paths.h"
#endif

namespace {

using mozc::config::Config;
using mozc::config::ConfigPatch;

#if defined(SUMI_IME_PREVIEW)
HRESULT ReadSumiProfileEnabled(BOOL& enabled) {
  const mozc::ScopedCOMInitializer com;
  if (FAILED(com.error_code()) && com.error_code() != RPC_E_CHANGED_MODE) {
    return com.error_code();
  }
  wil::com_ptr_nothrow<ITfInputProcessorProfiles> profiles;
  const HRESULT hr = ::TF_CreateInputProcessorProfiles(profiles.put());
  if (FAILED(hr) || !profiles) {
    return FAILED(hr) ? hr : E_FAIL;
  }
  using mozc::win32::TsfProfile;
  return profiles->IsEnabledLanguageProfile(TsfProfile::GetTextServiceGuid(),
                                            TsfProfile::GetLangId(),
                                            TsfProfile::GetProfileGuid(),
                                            &enabled);
}
#endif

static_assert(static_cast<int32_t>(SumiModeIconFont::kYuGothic) ==
              Config::WINDOWS_IME_MODE_FONT_YU_GOTHIC);
static_assert(static_cast<int32_t>(SumiModeIconFont::kMeiryo) ==
              Config::WINDOWS_IME_MODE_FONT_MEIRYO);
static_assert(static_cast<int32_t>(SumiModeIconFont::kYuMincho) ==
              Config::WINDOWS_IME_MODE_FONT_YU_MINCHO);
static_assert(static_cast<int32_t>(SumiModeIconFont::kMsGothic) ==
              Config::WINDOWS_IME_MODE_FONT_MS_GOTHIC);
static_assert(static_cast<int32_t>(SumiModeIconFont::kYuGothicUi) ==
              Config::WINDOWS_IME_MODE_FONT_YU_GOTHIC_UI);
static_assert(static_cast<int32_t>(SumiModeIconFont::kZenKakuGothicNew) ==
              Config::WINDOWS_IME_MODE_FONT_ZEN_KAKU_GOTHIC_NEW);
static_assert(static_cast<int32_t>(SumiModeIconFont::kZenKakuGothicAntique) ==
              Config::WINDOWS_IME_MODE_FONT_ZEN_KAKU_GOTHIC_ANTIQUE);
static_assert(static_cast<int32_t>(SumiModeIconFont::kBizUdGothic) ==
              Config::WINDOWS_IME_MODE_FONT_BIZ_UD_GOTHIC);
static_assert(mozc::config::kSumiFontFamilies.size() ==
              Config::WindowsImeModeFont_MAX + 1);

#if !defined(SUMI_IME_PREVIEW)
class PreviewIpcFactory final : public mozc::IPCClientFactoryInterface {
 public:
  explicit PreviewIpcFactory(std::string server_path)
      : server_path_(std::move(server_path)) {}

  std::unique_ptr<mozc::IPCClientInterface> NewClient(
      absl::string_view, absl::string_view) override {
    // Never connect to the installed IME, and verify the server executable
    // belongs to this staging directory before issuing any request.
    if (server_path_.empty()) {
      return nullptr;
    }
    return std::make_unique<mozc::IPCClient>(sumi::settings::kPreviewEndpoint,
                                             server_path_);
  }

  std::unique_ptr<mozc::IPCClientInterface> NewClient(
      absl::string_view name) override {
    return NewClient(name, "");
  }

 private:
  const std::string server_path_;
};
#endif

template <typename Operation>
SumiSettingsStatus WithClient(Operation operation) noexcept {
  try {
#if !defined(SUMI_IME_PREVIEW)
    const auto directory = sumi::settings::PreviewDirectory();
    if (!sumi::settings::UsePreviewProfile(directory, /*create=*/false)) {
      return kSettingsUnavailable;
    }
    PreviewIpcFactory ipc(mozc::win32::WideToUtf8(
        (directory / sumi::settings::kPreviewServerName).native()));
#endif
    mozc::client::Client client;
    client.set_timeout(absl::Seconds(3));
    client.set_suppress_error_dialog(true);
#if defined(SUMI_IME_PREVIEW)
    if (!client.IsValidRunLevel() || !client.EnsureConnection()) {
      return kSettingsUnavailable;
    }
#else
    client.SetIPCClientFactory(&ipc);
#endif
    return operation(client);
  } catch (...) {
    return kSettingsUnavailable;
  }
}

constexpr uint32_t kV3Fields =
    kEditLiveConversion | kEditModeIconFont | kEditModeIconSize;
constexpr uint32_t kV4Fields =
    kV3Fields | kEditModeIndicator | kEditEnabledInputModes;
constexpr uint32_t kV5Fields =
    kV4Fields | kEditModeIconWeight | kEditCandidateTypeface;
constexpr uint32_t kV6Fields =
    kV5Fields | kEditUnconvertedUnderline | kEditConvertedUnderline;
constexpr uint32_t kV7Fields = kV6Fields | kEditPreeditUnderlines;
constexpr uint32_t kV8Fields = kV7Fields | kEditHiraganaUnderlineWeight;
constexpr uint32_t kV9Fields =
    kV8Fields | kEditHiraganaUnderlinePattern | kEditConversionTargetEmphasis;
constexpr uint32_t kV10Fields = kV9Fields | kEditDigitWidth | kEditSymbolWidth;
constexpr uint32_t kV11Fields =
    kV10Fields | kEditHiraganaUnderlineLevel | kEditOtherUnderlineLevel;

// The binary protobuf includes settings that the current UI does not expose,
// including unknown fields. The framing and checksum detect corrupt backups.
constexpr std::string_view kBackupMagic = "SumiSettingsBackup/1\n";
constexpr DWORD kMaxBackupBytes = 1024 * 1024;
constexpr size_t kBackupHeaderSize = kBackupMagic.size() + sizeof(uint64_t);

std::string BackupHeader(std::string_view config) {
  std::string header(kBackupMagic);
  const uint64_t checksum = mozc::CityFingerprint(config);
  for (size_t byte = 0; byte < sizeof(checksum); ++byte) {
    header.push_back(static_cast<char>((checksum >> (byte * 8)) & 0xff));
  }
  return header;
}

SumiSettingsStatus WriteBackup(const wchar_t* path, std::string_view bytes) {
  GUID guid{};
  wchar_t suffix[39] = {};
  if (FAILED(::CoCreateGuid(&guid)) ||
      ::StringFromGUID2(guid, suffix, 39) == 0) {
    return kSettingsWriteFailed;
  }
  const std::wstring temporary = std::wstring(path) + suffix + L".tmp";
  wil::unique_hfile file(::CreateFileW(
      temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
      FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    return kSettingsWriteFailed;
  }
  DWORD written = 0;
  const bool complete =
      ::WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()),
                  &written, nullptr) &&
      written == bytes.size() && ::FlushFileBuffers(file.get());
  file.reset();
  if (complete && ::MoveFileExW(temporary.c_str(), path,
                                MOVEFILE_REPLACE_EXISTING |
                                    MOVEFILE_WRITE_THROUGH)) {
    return kSettingsOk;
  }
  ::DeleteFileW(temporary.c_str());
  return kSettingsWriteFailed;
}

SumiSettingsStatus ReadBackup(const wchar_t* path, Config& config) {
  const wil::unique_hfile file(::CreateFileW(
      path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL, nullptr));
  LARGE_INTEGER size{};
  if (!file || ::GetFileType(file.get()) != FILE_TYPE_DISK ||
      !::GetFileSizeEx(file.get(), &size)) {
    return kSettingsReadFailed;
  }
  if (size.QuadPart <= static_cast<LONGLONG>(kBackupHeaderSize) ||
      size.QuadPart > kMaxBackupBytes) {
    return kSettingsInvalidEdit;
  }
  std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
  DWORD count = 0;
  if (!::ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()),
                  &count, nullptr) ||
      count != bytes.size()) {
    return kSettingsReadFailed;
  }
  const auto payload = std::string_view(bytes).substr(kBackupHeaderSize);
  if (!bytes.starts_with(BackupHeader(payload)) ||
      !config.ParseFromArray(payload.data(), static_cast<int>(payload.size()))) {
    return kSettingsInvalidEdit;
  }
  return kSettingsOk;
}

void NotifyAppearanceChanged() {
#if defined(SUMI_IME_PREVIEW)
  if (const UINT message = mozc::win32::SumiModeIconAppearanceChangedMessage()) {
    ::PostMessageW(HWND_BROADCAST, message, 0, 0);
  }
#endif
}

SumiSettingsSnapshotV5 MakeSnapshot(const Config& config, uint64_t revision) {
  using namespace mozc::config;
  const int32_t icon_font = config.windows_ime_mode_font();
  const uint32_t icon_weight = config.windows_ime_mode_font_weight();
  const int32_t candidate_font = FindSumiFontId(config.suggest_window_font_name());
  const uint32_t candidate_weight = config.suggest_window_font_weight();
  return {{revision, config.use_live_conversion(),
           static_cast<SumiModeIconFont>(icon_font),
           config.windows_ime_mode_size_percent(),
           config.has_use_mode_indicator() && config.use_mode_indicator(),
           config.sumi_enabled_input_modes()},
          IsSumiTypefaceValid(icon_font, icon_weight) ? icon_weight : 0,
          candidate_font,
          candidate_font == kSumiSystemCandidateFont
              ? 0u
              : (IsSumiCandidateTypefaceValid(candidate_font, candidate_weight)
                     ? candidate_weight
                     : 400u)};
}

SumiSettingsSnapshotV7 MakeSnapshotV7(const Config& config, uint64_t revision) {
  return {MakeSnapshot(config, revision),
          config.sumi_show_unconverted_underline(),
          config.sumi_bold_converted_underline(),
          config.sumi_show_preedit_underlines()};
}

SumiSettingsSnapshotV9 MakeSnapshotV9(const Config& config, uint64_t revision) {
  return {MakeSnapshotV7(config, revision), config.sumi_bold_hiragana_underline(),
          config.sumi_dashed_hiragana_underline(),
          config.sumi_emphasize_conversion_target()};
}

SumiSettingsSnapshotV10 MakeSnapshotV10(const Config& config,
                                       uint64_t revision) {
  return {MakeSnapshotV9(config, revision), config.sumi_half_width_digits(),
          config.sumi_half_width_symbols()};
}

SumiSettingsSnapshotV11 MakeSnapshotV11(const Config& config,
                                       uint64_t revision) {
  using mozc::config::ResolveSumiUnderlineLevel;
  return {MakeSnapshotV10(config, revision),
          ResolveSumiUnderlineLevel(config.sumi_hiragana_underline_level(),
                                    config.sumi_bold_hiragana_underline()),
          ResolveSumiUnderlineLevel(config.sumi_other_underline_level(),
                                    config.sumi_bold_converted_underline())};
}

SumiSettingsSnapshotV6 AsV6(const SumiSettingsSnapshotV7& snapshot) {
  return {snapshot.base, snapshot.show_unconverted_underline,
          snapshot.bold_converted_underline};
}

SumiSettingsSnapshotV4 AsV4(const SumiSettingsSnapshotV5& snapshot) {
  auto base = snapshot.base;
  if (static_cast<int32_t>(base.mode_icon_font) >=
      mozc::config::kSumiLegacyModeFontCount) {
    base.mode_icon_font = SumiModeIconFont::kYuGothic;
  }
  return base;
}

SumiSettingsSnapshotV3 AsV3(const SumiSettingsSnapshotV4& snapshot) {
  return {snapshot.revision, snapshot.live_conversion, snapshot.mode_icon_font,
          snapshot.mode_icon_size_percent};
}

SumiSettingsSnapshotV2 WithoutSize(const SumiSettingsSnapshotV3& snapshot) {
  return {snapshot.revision, snapshot.live_conversion, snapshot.mode_icon_font};
}

SumiSettingsStatus PatchSettings(const ConfigPatch& patch,
                                 SumiSettingsSnapshotV11& current) noexcept {
  return WithClient([&](mozc::client::Client& client) {
    Config config;
    uint64_t revision = 0;
    switch (client.PatchConfig(patch, config, revision)) {
      case ConfigPatch::SAVED:
        current = MakeSnapshotV11(config, revision);
        return kSettingsOk;
      case ConfigPatch::CONFLICT:
        current = MakeSnapshotV11(config, revision);
        return kSettingsConflict;
      case ConfigPatch::WRITE_FAILED:
        return kSettingsWriteFailed;
      case ConfigPatch::INVALID_PATCH:
        return kSettingsInvalidEdit;
      default:
        return kSettingsUnavailable;
    }
  });
}

}  // namespace

bool sumi::settings::RequestUserDictionaryReload() noexcept {
#if defined(SUMI_IME_PREVIEW)
  return WithClient([](mozc::client::Client& client) {
    return client.Reload() ? kSettingsOk : kSettingsUnavailable;
  }) == kSettingsOk;
#else
  return true;
#endif
}

SumiSettingsStatus SumiReadLiveConversionV1(
    uint64_t* revision, int32_t* enabled) noexcept {
  if (revision == nullptr || enabled == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV2 current{};
  const SumiSettingsStatus status = SumiReadSettingsV2(&current);
  if (status == kSettingsOk) {
    *revision = current.revision;
    *enabled = current.live_conversion;
  }
  return status;
}

SumiSettingsStatus SumiSaveLiveConversionV1(
    uint64_t expected_revision, int32_t enabled, uint64_t* new_revision,
    int32_t* saved_enabled) noexcept {
  if (expected_revision == 0 || (enabled != 0 && enabled != 1) ||
      new_revision == nullptr || saved_enabled == nullptr) {
    return kSettingsInvalidEdit;
  }
  ConfigPatch patch;
  patch.set_expected_revision(expected_revision);
  patch.set_use_live_conversion(enabled != 0);
  SumiSettingsSnapshotV11 current{};
  const SumiSettingsStatus status = PatchSettings(patch, current);
  if (status == kSettingsOk) {
    const auto& saved = current.base.base.base.base.base;
    *new_revision = saved.revision;
    *saved_enabled = saved.live_conversion;
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV2(
    SumiSettingsSnapshotV2* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV3 snapshot{};
  const auto status = SumiReadSettingsV3(&snapshot);
  if (status == kSettingsOk) {
    *current = WithoutSize(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV3(
    SumiSettingsSnapshotV3* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV4 snapshot{};
  const auto status = SumiReadSettingsV4(&snapshot);
  if (status == kSettingsOk) {
    *current = AsV3(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV4(
    SumiSettingsSnapshotV4* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV5 snapshot{};
  const auto status = SumiReadSettingsV5(&snapshot);
  if (status == kSettingsOk) {
    *current = AsV4(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV5(
    SumiSettingsSnapshotV5* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV6 snapshot{};
  const auto status = SumiReadSettingsV6(&snapshot);
  if (status == kSettingsOk) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV6(
    SumiSettingsSnapshotV6* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV7 snapshot{};
  const auto status = SumiReadSettingsV7(&snapshot);
  if (status == kSettingsOk) {
    *current = AsV6(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV7(
    SumiSettingsSnapshotV7* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV8 snapshot{};
  const auto status = SumiReadSettingsV8(&snapshot);
  if (status == kSettingsOk) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV8(
    SumiSettingsSnapshotV8* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV9 snapshot{};
  const auto status = SumiReadSettingsV9(&snapshot);
  if (status == kSettingsOk) {
    *current = {snapshot.base, snapshot.bold_hiragana_underline};
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV9(
    SumiSettingsSnapshotV9* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV10 snapshot{};
  const auto status = SumiReadSettingsV10(&snapshot);
  if (status == kSettingsOk) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV10(
    SumiSettingsSnapshotV10* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  SumiSettingsSnapshotV11 snapshot{};
  const auto status = SumiReadSettingsV11(&snapshot);
  if (status == kSettingsOk) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiReadSettingsV11(
    SumiSettingsSnapshotV11* current) noexcept {
  if (current == nullptr) {
    return kSettingsInvalidEdit;
  }
  return WithClient([&](mozc::client::Client& client) {
    Config config;
    uint64_t revision = 0;
    if (!client.GetConfigSnapshot(config, revision)) {
      return kSettingsUnavailable;
    }
    *current = MakeSnapshotV11(config, revision);
    return kSettingsOk;
  });
}

SumiSettingsStatus SumiPatchSettingsV2(
    uint64_t expected_revision, const SumiSettingsEditV2* edit,
    SumiSettingsSnapshotV2* current) noexcept {
  if (edit == nullptr || current == nullptr ||
      (edit->fields & kEditModeIconSize) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV3 expanded{
      edit->fields,
      (edit->fields & kEditLiveConversion) ? edit->live_conversion : 0,
      (edit->fields & kEditModeIconFont) ? edit->mode_icon_font
                                        : SumiModeIconFont{},
      0};
  SumiSettingsSnapshotV3 snapshot{};
  const auto status = SumiPatchSettingsV3(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = WithoutSize(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV3(
    uint64_t expected_revision, const SumiSettingsEditV3* edit,
    SumiSettingsSnapshotV3* current) noexcept {
  if (edit == nullptr || current == nullptr || (edit->fields & ~kV3Fields)) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV4 expanded{
      edit->fields,
      (edit->fields & kEditLiveConversion) ? edit->live_conversion : 0,
      (edit->fields & kEditModeIconFont) ? edit->mode_icon_font : SumiModeIconFont{},
      (edit->fields & kEditModeIconSize) ? edit->mode_icon_size_percent : 0,
      0, 0};
  SumiSettingsSnapshotV4 snapshot{};
  const auto status = SumiPatchSettingsV4(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = AsV3(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV4(
    uint64_t expected_revision, const SumiSettingsEditV4* edit,
    SumiSettingsSnapshotV4* current) noexcept {
  if (edit == nullptr || current == nullptr || (edit->fields & ~kV4Fields) ||
      ((edit->fields & kEditModeIconFont) &&
       static_cast<int32_t>(edit->mode_icon_font) >=
           mozc::config::kSumiLegacyModeFontCount)) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV5 expanded{*edit, 0, 0, 0};
  SumiSettingsSnapshotV5 snapshot{};
  const auto status =
      SumiPatchSettingsV5(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = AsV4(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV5(
    uint64_t expected_revision, const SumiSettingsEditV5* request,
    SumiSettingsSnapshotV5* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.fields & ~kV5Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV6 expanded{*request, 0, 0};
  SumiSettingsSnapshotV6 snapshot{};
  const auto status =
      SumiPatchSettingsV6(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV6(
    uint64_t expected_revision, const SumiSettingsEditV6* request,
    SumiSettingsSnapshotV6* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.base.fields & ~kV6Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV7 expanded{
      request->base, request->show_unconverted_underline,
      request->bold_converted_underline, 0};
  SumiSettingsSnapshotV7 snapshot{};
  const auto status =
      SumiPatchSettingsV7(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = AsV6(snapshot);
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV7(
    uint64_t expected_revision, const SumiSettingsEditV7* request,
    SumiSettingsSnapshotV7* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.base.fields & ~kV7Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV8 expanded{*request, 0};
  SumiSettingsSnapshotV8 snapshot{};
  const auto status = SumiPatchSettingsV8(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV8(
    uint64_t expected_revision, const SumiSettingsEditV8* request,
    SumiSettingsSnapshotV8* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.base.base.fields & ~kV8Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV9 expanded{request->base,
                                    request->bold_hiragana_underline, 0, 0};
  SumiSettingsSnapshotV9 snapshot{};
  const auto status = SumiPatchSettingsV9(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = {snapshot.base, snapshot.bold_hiragana_underline};
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV9(
    uint64_t expected_revision, const SumiSettingsEditV9* request,
    SumiSettingsSnapshotV9* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.base.base.fields & ~kV9Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV10 expanded{*request, 0, 0};
  SumiSettingsSnapshotV10 snapshot{};
  const auto status =
      SumiPatchSettingsV10(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV10(
    uint64_t expected_revision, const SumiSettingsEditV10* request,
    SumiSettingsSnapshotV10* current) noexcept {
  if (request == nullptr || current == nullptr ||
      (request->base.base.base.base.fields & ~kV10Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const SumiSettingsEditV11 expanded{*request, 0, 0};
  SumiSettingsSnapshotV11 snapshot{};
  const auto status =
      SumiPatchSettingsV11(expected_revision, &expanded, &snapshot);
  if (status == kSettingsOk || status == kSettingsConflict) {
    *current = snapshot.base;
  }
  return status;
}

SumiSettingsStatus SumiPatchSettingsV11(
    uint64_t expected_revision, const SumiSettingsEditV11* request,
    SumiSettingsSnapshotV11* current) noexcept {
  if (expected_revision == 0 || request == nullptr || current == nullptr) {
    return kSettingsInvalidEdit;
  }
  const auto& input_width = request->base;
  const auto& underlines = input_width.base;
  const auto& previous = underlines.base;
  const auto& v5 = previous.base;
  const auto* edit = &v5.base;
  if (edit->fields == 0 || (edit->fields & ~kV11Fields) != 0) {
    return kSettingsInvalidEdit;
  }
  const bool save_live = (edit->fields & kEditLiveConversion) != 0;
  const bool save_font = (edit->fields & kEditModeIconFont) != 0;
  const bool save_size = (edit->fields & kEditModeIconSize) != 0;
  const bool save_indicator = (edit->fields & kEditModeIndicator) != 0;
  const bool save_modes = (edit->fields & kEditEnabledInputModes) != 0;
  const bool save_weight = (edit->fields & kEditModeIconWeight) != 0;
  const bool save_candidate = (edit->fields & kEditCandidateTypeface) != 0;
  const bool save_unconverted = (edit->fields & kEditUnconvertedUnderline) != 0;
  const bool save_converted = (edit->fields & kEditConvertedUnderline) != 0;
  const bool save_underline_visibility = (edit->fields & kEditPreeditUnderlines) != 0;
  const bool save_hiragana_weight =
      (edit->fields & kEditHiraganaUnderlineWeight) != 0;
  const bool save_hiragana_pattern =
      (edit->fields & kEditHiraganaUnderlinePattern) != 0;
  const bool save_target_emphasis =
      (edit->fields & kEditConversionTargetEmphasis) != 0;
  const bool save_digit_width = (edit->fields & kEditDigitWidth) != 0;
  const bool save_symbol_width = (edit->fields & kEditSymbolWidth) != 0;
  const bool save_hiragana_level =
      (edit->fields & kEditHiraganaUnderlineLevel) != 0;
  const bool save_other_level = (edit->fields & kEditOtherUnderlineLevel) != 0;
  const int32_t font = save_font ? static_cast<int32_t>(edit->mode_icon_font) : 0;
  if ((save_live && edit->live_conversion != 0 && edit->live_conversion != 1) ||
      (save_font && !mozc::config::IsSumiTypefaceValid(
                        font, save_weight ? v5.mode_icon_weight : 0)) ||
      (save_weight && !save_font) ||
      (save_candidate && !mozc::config::IsSumiCandidateTypefaceValid(
                             v5.candidate_font, v5.candidate_font_weight)) ||
      (save_size && !mozc::config::IsSumiModeIconSizeValid(
                        edit->mode_icon_size_percent)) ||
      (save_indicator && edit->mode_indicator != 0 && edit->mode_indicator != 1) ||
      (save_unconverted && previous.show_unconverted_underline != 0 &&
       previous.show_unconverted_underline != 1) ||
      (save_converted && previous.bold_converted_underline != 0 &&
       previous.bold_converted_underline != 1) ||
      (save_underline_visibility && previous.show_preedit_underlines != 0 &&
       previous.show_preedit_underlines != 1) ||
      (save_hiragana_weight && underlines.bold_hiragana_underline != 0 &&
       underlines.bold_hiragana_underline != 1) ||
      (save_hiragana_pattern && underlines.dashed_hiragana_underline != 0 &&
       underlines.dashed_hiragana_underline != 1) ||
      (save_target_emphasis && underlines.emphasize_conversion_target != 0 &&
       underlines.emphasize_conversion_target != 1) ||
      (save_digit_width && input_width.half_width_digits != 0 &&
       input_width.half_width_digits != 1) ||
      (save_symbol_width && input_width.half_width_symbols != 0 &&
       input_width.half_width_symbols != 1) ||
      (save_hiragana_level && !mozc::config::IsSumiUnderlineLevelValid(
                                 request->hiragana_underline_level)) ||
      (save_other_level && !mozc::config::IsSumiUnderlineLevelValid(
                              request->other_underline_level)) ||
      (save_modes && !mozc::config::IsSumiInputModeMaskValid(
                         edit->enabled_input_modes))) {
    return kSettingsInvalidEdit;
  }

  try {
    ConfigPatch patch;
    patch.set_expected_revision(expected_revision);
    const bool with_fonts = save_weight || save_candidate ||
        (save_font && font >= mozc::config::kSumiLegacyModeFontCount);
    auto* fields = (save_hiragana_level || save_other_level)
                       ? patch.mutable_sumi_settings_with_underline_levels()
                   : (save_digit_width || save_symbol_width)
                       ? patch.mutable_sumi_settings_with_input_width()
                   : (save_hiragana_pattern || save_target_emphasis)
                       ? patch.mutable_sumi_settings_with_underline_styles()
                   : save_hiragana_weight
                       ? patch.mutable_sumi_settings_with_script_underlines()
                   : save_underline_visibility
                       ? patch.mutable_sumi_settings_with_underline_visibility()
                   : (save_unconverted || save_converted)
                       ? patch.mutable_sumi_settings_with_underlines()
                   : with_fonts ? patch.mutable_sumi_settings_with_fonts()
                   : (save_indicator || save_modes)
                       ? patch.mutable_sumi_windows_settings()
                   : save_size ? patch.mutable_sumi_settings_with_mode_size()
                               : patch.mutable_sumi_settings();
    if (save_live) {
      fields->set_use_live_conversion(edit->live_conversion != 0);
    }
    if (save_font) {
      fields->set_windows_ime_mode_font(
          static_cast<Config::WindowsImeModeFont>(font));
    }
    if (save_weight) {
      fields->set_windows_ime_mode_font_weight(v5.mode_icon_weight);
    }
    if (save_candidate) {
      fields->set_sumi_candidate_font_id(v5.candidate_font);
      fields->set_sumi_candidate_font_weight(v5.candidate_font_weight);
    }
    if (save_size) {
      fields->set_windows_ime_mode_size_percent(edit->mode_icon_size_percent);
    }
    if (save_indicator) {
      fields->set_use_mode_indicator(edit->mode_indicator != 0);
    }
    if (save_modes) {
      fields->set_sumi_enabled_input_modes(edit->enabled_input_modes);
    }
    if (save_unconverted) {
      fields->set_sumi_show_unconverted_underline(
          previous.show_unconverted_underline != 0);
    }
    if (save_converted) {
      fields->set_sumi_bold_converted_underline(
          previous.bold_converted_underline != 0);
    }
    if (save_underline_visibility) {
      fields->set_sumi_show_preedit_underlines(
          previous.show_preedit_underlines != 0);
    }
    if (save_hiragana_weight) {
      fields->set_sumi_bold_hiragana_underline(
          underlines.bold_hiragana_underline != 0);
    }
    if (save_hiragana_pattern) {
      fields->set_sumi_dashed_hiragana_underline(
          underlines.dashed_hiragana_underline != 0);
    }
    if (save_target_emphasis) {
      fields->set_sumi_emphasize_conversion_target(
          underlines.emphasize_conversion_target != 0);
    }
    if (save_digit_width) {
      fields->set_sumi_half_width_digits(input_width.half_width_digits != 0);
    }
    if (save_symbol_width) {
      fields->set_sumi_half_width_symbols(input_width.half_width_symbols != 0);
    }
    if (save_hiragana_level) {
      fields->set_sumi_hiragana_underline_level(request->hiragana_underline_level);
    }
    if (save_other_level) {
      fields->set_sumi_other_underline_level(request->other_underline_level);
    }
    const SumiSettingsStatus status = PatchSettings(patch, *current);
    if (status == kSettingsOk &&
        (save_font || save_size || save_indicator || save_modes ||
         save_unconverted || save_converted || save_underline_visibility ||
         save_hiragana_weight || save_hiragana_pattern || save_target_emphasis ||
         save_hiragana_level || save_other_level)) {
      NotifyAppearanceChanged();
    }
    return status;
  } catch (...) {
    return kSettingsUnavailable;
  }
}

int32_t SumiReadDiagnosticLogV1(int32_t* recording, int32_t* has_log,
                               wchar_t* directory,
                               uint32_t directory_capacity) noexcept {
  if (!recording || !has_log || !directory || directory_capacity == 0) {
    return E_INVALIDARG;
  }
#if defined(SUMI_IME_PREVIEW)
  mozc::win32::sumi_diagnostics::State state;
  const HRESULT hr = mozc::win32::sumi_diagnostics::ReadState(state);
  if (FAILED(hr)) {
    return hr;
  }
  if (state.directory.size() >= directory_capacity) {
    return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
  }
  std::copy_n(state.directory.c_str(), state.directory.size() + 1, directory);
  *recording = state.recording;
  *has_log = state.has_log;
  return S_OK;
#else
  return E_NOTIMPL;
#endif
}

int32_t SumiSetDiagnosticLogV1(int32_t recording) noexcept {
  if (recording != 0 && recording != 1) {
    return E_INVALIDARG;
  }
#if defined(SUMI_IME_PREVIEW)
  using namespace mozc::win32::sumi_diagnostics;
  const HRESULT hr = SetRecording(recording != 0);
  if (SUCCEEDED(hr) && recording != 0) {
    // Record even when TSF never loads the TIP (e.g., a missing MSIX profile).
    BOOL enabled = FALSE;
    const HRESULT result = ReadSumiProfileEnabled(enabled);
    Record(Event::kProfileStatus, result, SUCCEEDED(result) && enabled);
  }
  return hr;
#else
  return E_NOTIMPL;
#endif
}

SumiSettingsStatus SumiExportSettingsV1(const wchar_t* path) noexcept {
  if (path == nullptr || *path == L'\0') {
    return kSettingsInvalidEdit;
  }
  constexpr std::wstring_view extension = kSumiSettingsBackupExtension;
  const std::wstring_view destination(path);
  // Never allow export over a profile file such as config1.db.
  if (destination.size() <= extension.size() ||
      ::CompareStringOrdinal(
          destination.data() + destination.size() - extension.size(),
          static_cast<int>(extension.size()), extension.data(),
          static_cast<int>(extension.size()), TRUE) != CSTR_EQUAL) {
    return kSettingsWriteFailed;
  }
  return WithClient([&](mozc::client::Client& client) {
    Config config;
    uint64_t revision = 0;
    if (!client.GetConfigSnapshot(config, revision)) {
      return kSettingsUnavailable;
    }
    std::string payload;
    if (!config.SerializeToString(&payload) || payload.empty() ||
        payload.size() > kMaxBackupBytes - kBackupHeaderSize) {
      return kSettingsWriteFailed;
    }
    return WriteBackup(path, BackupHeader(payload).append(payload));
  });
}

SumiSettingsStatus SumiRestoreSettingsV1(
    const wchar_t* path, uint64_t expected_revision) noexcept {
  if (path == nullptr || *path == L'\0' || expected_revision == 0) {
    return kSettingsInvalidEdit;
  }
  try {
    ConfigPatch patch;
    const auto status = ReadBackup(path, *patch.mutable_sumi_restore_config());
    if (status != kSettingsOk) {
      return status;
    }
    patch.set_expected_revision(expected_revision);
    SumiSettingsSnapshotV11 snapshot{};
    const auto saved = PatchSettings(patch, snapshot);
    if (saved == kSettingsOk) {
      NotifyAppearanceChanged();
    }
    return saved;
  } catch (...) {
    return kSettingsUnavailable;
  }
}
