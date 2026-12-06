// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_SETTINGS_BACKEND_H_
#define SUMI_WIN32_SETTINGS_BACKEND_H_

#include <cstdint>

// The caller owns all storage. Nothing allocated by the backend crosses the
// compiler/CRT boundary. The export names are versioned.
enum SumiSettingsStatus : int32_t {
  kSettingsUnavailable = 0,
  kSettingsOk = 1,
  kSettingsConflict = 2,
  kSettingsWriteFailed = 3,
  kSettingsInvalidEdit = 4,
  kSettingsReadFailed = 5,
};

inline constexpr wchar_t kSumiSettingsBackupExtension[] = L".sumi-settings";

enum class SumiModeIconFont : int32_t {
  kYuGothic = 0,
  kMeiryo = 1,
  kYuMincho = 2,
  kMsGothic = 3,
  kYuGothicUi = 4,
  kZenKakuGothicNew = 5,
  kZenKakuGothicAntique = 6,
  kBizUdGothic = 7,
};

enum SumiSettingsField : uint32_t {
  kEditLiveConversion = 1 << 0,
  kEditModeIconFont = 1 << 1,
  kEditModeIconSize = 1 << 2,
  kEditModeIndicator = 1 << 3,
  kEditEnabledInputModes = 1 << 4,
  kEditModeIconWeight = 1 << 5,
  kEditCandidateTypeface = 1 << 6,
  kEditUnconvertedUnderline = 1 << 7,
  kEditConvertedUnderline = 1 << 8,
  kEditPreeditUnderlines = 1 << 9,
  kEditHiraganaUnderlineWeight = 1 << 10,
  kEditHiraganaUnderlinePattern = 1 << 11,
  kEditConversionTargetEmphasis = 1 << 12,
  kEditDigitWidth = 1 << 13,
  kEditSymbolWidth = 1 << 14,
  kEditHiraganaUnderlineLevel = 1 << 15,
  kEditOtherUnderlineLevel = 1 << 16,
};

struct SumiSettingsSnapshotV2 {
  uint64_t revision;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
};

struct SumiSettingsEditV2 {
  uint32_t fields;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
};

struct SumiSettingsSnapshotV3 {
  uint64_t revision;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
  uint32_t mode_icon_size_percent;
};

struct SumiSettingsEditV3 {
  uint32_t fields;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
  uint32_t mode_icon_size_percent;
};

struct SumiSettingsSnapshotV4 {
  uint64_t revision;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
  uint32_t mode_icon_size_percent;
  int32_t mode_indicator;
  uint32_t enabled_input_modes;
};

struct SumiSettingsEditV4 {
  uint32_t fields;
  int32_t live_conversion;
  SumiModeIconFont mode_icon_font;
  uint32_t mode_icon_size_percent;
  int32_t mode_indicator;
  uint32_t enabled_input_modes;
};

struct SumiSettingsSnapshotV5 {
  SumiSettingsSnapshotV4 base;
  uint32_t mode_icon_weight;
  int32_t candidate_font;
  uint32_t candidate_font_weight;
};

struct SumiSettingsEditV5 {
  SumiSettingsEditV4 base;
  uint32_t mode_icon_weight;
  int32_t candidate_font;
  uint32_t candidate_font_weight;
};

struct SumiSettingsSnapshotV6 {
  SumiSettingsSnapshotV5 base;
  int32_t show_unconverted_underline;
  int32_t bold_converted_underline;
};

struct SumiSettingsEditV6 {
  SumiSettingsEditV5 base;
  int32_t show_unconverted_underline;
  int32_t bold_converted_underline;
};

struct SumiSettingsSnapshotV7 {
  SumiSettingsSnapshotV5 base;
  int32_t show_unconverted_underline;
  int32_t bold_converted_underline;
  int32_t show_preedit_underlines;
};

struct SumiSettingsEditV7 {
  SumiSettingsEditV5 base;
  int32_t show_unconverted_underline;
  int32_t bold_converted_underline;
  int32_t show_preedit_underlines;
};

struct SumiSettingsSnapshotV8 {
  SumiSettingsSnapshotV7 base;
  int32_t bold_hiragana_underline;
};

struct SumiSettingsEditV8 {
  SumiSettingsEditV7 base;
  int32_t bold_hiragana_underline;
};

struct SumiSettingsSnapshotV9 {
  SumiSettingsSnapshotV7 base;
  int32_t bold_hiragana_underline;
  int32_t dashed_hiragana_underline;
  int32_t emphasize_conversion_target;
};

struct SumiSettingsEditV9 {
  SumiSettingsEditV7 base;
  int32_t bold_hiragana_underline;
  int32_t dashed_hiragana_underline;
  int32_t emphasize_conversion_target;
};

struct SumiSettingsSnapshotV10 {
  SumiSettingsSnapshotV9 base;
  int32_t half_width_digits;
  int32_t half_width_symbols;
};

struct SumiSettingsEditV10 {
  SumiSettingsEditV9 base;
  int32_t half_width_digits;
  int32_t half_width_symbols;
};

struct SumiSettingsSnapshotV11 {
  SumiSettingsSnapshotV10 base;
  uint32_t hiragana_underline_level;
  uint32_t other_underline_level;
};

struct SumiSettingsEditV11 {
  SumiSettingsEditV10 base;
  uint32_t hiragana_underline_level;
  uint32_t other_underline_level;
};

#ifdef SUMI_SETTINGS_BACKEND_EXPORTS
#define SUMI_SETTINGS_EXPORT __declspec(dllexport)
#else
#define SUMI_SETTINGS_EXPORT
#endif

extern "C" {
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadLiveConversionV1(uint64_t* revision, int32_t* enabled) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiSaveLiveConversionV1(
    uint64_t expected_revision, int32_t enabled, uint64_t* new_revision,
    int32_t* saved_enabled) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV2(SumiSettingsSnapshotV2* current) noexcept;
// On success or conflict, |current| contains the latest server snapshot.
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV2(
    uint64_t expected_revision, const SumiSettingsEditV2* edit,
    SumiSettingsSnapshotV2* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV3(SumiSettingsSnapshotV3* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV3(
    uint64_t expected_revision, const SumiSettingsEditV3* edit,
    SumiSettingsSnapshotV3* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV4(SumiSettingsSnapshotV4* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV4(
    uint64_t expected_revision, const SumiSettingsEditV4* edit,
    SumiSettingsSnapshotV4* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV5(SumiSettingsSnapshotV5* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV5(
    uint64_t expected_revision, const SumiSettingsEditV5* edit,
    SumiSettingsSnapshotV5* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV6(SumiSettingsSnapshotV6* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV6(
    uint64_t expected_revision, const SumiSettingsEditV6* edit,
    SumiSettingsSnapshotV6* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV7(SumiSettingsSnapshotV7* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV7(
    uint64_t expected_revision, const SumiSettingsEditV7* edit,
    SumiSettingsSnapshotV7* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV8(SumiSettingsSnapshotV8* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV8(
    uint64_t expected_revision, const SumiSettingsEditV8* edit,
    SumiSettingsSnapshotV8* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV9(SumiSettingsSnapshotV9* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV9(
    uint64_t expected_revision, const SumiSettingsEditV9* edit,
    SumiSettingsSnapshotV9* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV10(SumiSettingsSnapshotV10* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV10(
    uint64_t expected_revision, const SumiSettingsEditV10* edit,
    SumiSettingsSnapshotV10* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiReadSettingsV11(SumiSettingsSnapshotV11* current) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus SumiPatchSettingsV11(
    uint64_t expected_revision, const SumiSettingsEditV11* edit,
    SumiSettingsSnapshotV11* current) noexcept;

// Diagnostics run locally, independently of the conversion server and backup.
// These return HRESULTs. directory_capacity is in wchar_t, including the NUL.
SUMI_SETTINGS_EXPORT int32_t SumiReadDiagnosticLogV1(
    int32_t* recording, int32_t* has_log, wchar_t* directory,
    uint32_t directory_capacity) noexcept;
SUMI_SETTINGS_EXPORT int32_t
SumiSetDiagnosticLogV1(int32_t recording) noexcept;

// The caller chooses the file path. The backup contains the complete Config,
// not user dictionaries or learning data. Restore is revision-checked.
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiExportSettingsV1(const wchar_t* path) noexcept;
SUMI_SETTINGS_EXPORT SumiSettingsStatus
SumiRestoreSettingsV1(const wchar_t* path, uint64_t expected_revision) noexcept;
}

#undef SUMI_SETTINGS_EXPORT

#endif  // SUMI_WIN32_SETTINGS_BACKEND_H_
