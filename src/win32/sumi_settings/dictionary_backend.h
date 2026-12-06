// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_SETTINGS_DICTIONARY_BACKEND_H_
#define SUMI_WIN32_SETTINGS_DICTIONARY_BACKEND_H_

#include <cstdint>

enum SumiDictionaryStatus : int32_t {
  kDictionaryUnavailable = 0,
  kDictionaryOk,
  kDictionaryConflict,
  kDictionaryLocked,
  kDictionaryReadFailed,
  kDictionaryWriteFailed,
  kDictionaryInvalid,
  kDictionaryDuplicate,
  kDictionaryFull,
  kDictionarySavedReloadPending,
  kDictionarySavedSizeWarning,
};

enum class SumiDictionaryAction : int32_t {
  kCreate,
  kRename,
  kDelete,
  kAddWord,
  kEditWord,
  kDeleteWord,
};

inline constexpr uint32_t kSumiDictionaryPageSize = 50;
inline constexpr int32_t kSumiDictionaryDefaultPos = 1;

// The caller owns the results and may copy text during a visitor call.
// All text is null-terminated UTF-16; the backend retains no pointers.
struct SumiDictionaryVisitorV1 {
  void* context;
  bool (*dictionary)(void*, uint64_t id, const wchar_t* name) noexcept;
  bool (*word)(void*, uint32_t index, int32_t pos, const wchar_t* reading,
               const wchar_t* value, const wchar_t* comment) noexcept;
};

struct SumiDictionaryPageV1 {
  uint64_t dictionary_id;
  uint64_t revision;
  uint32_t total_matches;
};

struct SumiDictionaryEditV1 {
  SumiDictionaryAction action;
  uint64_t dictionary_id;
  uint64_t expected_revision;
  uint32_t word_index;
  int32_t pos;
  const wchar_t* dictionary_name;
  const wchar_t* reading;
  const wchar_t* word;
  const wchar_t* comment;
};

#ifdef SUMI_SETTINGS_BACKEND_EXPORTS
#define SUMI_DICTIONARY_EXPORT __declspec(dllexport)
#else
#define SUMI_DICTIONARY_EXPORT
#endif

extern "C" {
// Lists all dictionary names and one page of filtered words from the selected
// dictionary. A missing/zero |dictionary_id| selects the first dictionary.
SUMI_DICTIONARY_EXPORT SumiDictionaryStatus SumiReadUserDictionaryV1(
    uint64_t dictionary_id, const wchar_t* query, uint32_t offset,
    const SumiDictionaryVisitorV1* visitor, SumiDictionaryPageV1* page) noexcept;

// Except for creating a dictionary, a write must match the read revision.
// On a saved outcome, |selected_id| is the dictionary to load next (0 on delete).
SUMI_DICTIONARY_EXPORT SumiDictionaryStatus SumiEditUserDictionaryV1(
    const SumiDictionaryEditV1* edit, uint64_t* selected_id) noexcept;

SUMI_DICTIONARY_EXPORT SumiDictionaryStatus SumiVisitDictionaryPosV1(
    bool (*visit)(void*, int32_t pos, const wchar_t* label) noexcept,
    void* context) noexcept;
}

#undef SUMI_DICTIONARY_EXPORT

namespace sumi::settings {
// The production bridge requests a reload from the same server as settings.
// The isolated preview has no conversion engine to reload.
bool RequestUserDictionaryReload() noexcept;
}  // namespace sumi::settings

#endif  // SUMI_WIN32_SETTINGS_DICTIONARY_BACKEND_H_
