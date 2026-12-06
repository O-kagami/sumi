// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/sumi_settings/dictionary_backend.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "base/hash.h"
#include "base/win32/wide_char.h"
#include "dictionary/user_dictionary_storage.h"
#include "dictionary/user_dictionary_util.h"
#include "dictionary/user_pos.h"
#include "protocol/user_dictionary_storage.pb.h"
#if !defined(SUMI_IME_PREVIEW)
#include "win32/sumi_settings/preview_environment.h"
#endif

namespace {

using mozc::UserDictionaryStorage;
using mozc::user_dictionary::UserDictionary;
using mozc::win32::Utf8ToWide;
using mozc::win32::WideToUtf8;
namespace ud = mozc::user_dictionary;

static_assert(kSumiDictionaryDefaultPos == UserDictionary::NOUN);

std::unique_ptr<UserDictionaryStorage> OpenStorage() {
#if !defined(SUMI_IME_PREVIEW)
  if (!sumi::settings::UsePreviewProfile(sumi::settings::PreviewDirectory(),
                                         /*create=*/false)) {
    return nullptr;
  }
#endif
  return std::make_unique<UserDictionaryStorage>();
}

bool LoadStorage(UserDictionaryStorage& storage) {
  const auto result = storage.Load();
  return result.ok() || absl::IsNotFound(result);
}

uint64_t Revision(const UserDictionary& dictionary) {
  // Hash the whole selected dictionary, including fields the UI doesn't edit.
  // A row index must never act on a newer list after another writer changed it.
  const uint64_t revision =
      mozc::CityFingerprint(dictionary.SerializeAsString());
  return revision == 0 ? 1 : revision;
}

SumiDictionaryStatus EditStatus(const absl::Status& status) {
  if (status.ok()) {
    return kDictionaryOk;
  }
  switch (status.raw_code()) {
    case ud::DICTIONARY_NAME_DUPLICATED:
      return kDictionaryDuplicate;
    case ud::DICTIONARY_SIZE_LIMIT_EXCEEDED:
      return kDictionaryFull;
    default:
      return kDictionaryInvalid;
  }
}

SumiDictionaryStatus EditWord(const SumiDictionaryEditV1& edit,
                             UserDictionary& dictionary) {
  const bool add = edit.action == SumiDictionaryAction::kAddWord;
  if (!add && edit.word_index >= dictionary.entries_size()) {
    return kDictionaryConflict;
  }
  if (edit.action == SumiDictionaryAction::kDeleteWord) {
    dictionary.mutable_entries()->DeleteSubrange(edit.word_index, 1);
    return kDictionaryOk;
  }
  if (edit.reading == nullptr || edit.word == nullptr || edit.comment == nullptr ||
      !UserDictionary::PosType_IsValid(edit.pos)) {
    return kDictionaryInvalid;
  }
  if (add && UserDictionaryStorage::IsDictionaryFull(dictionary)) {
    return kDictionaryFull;
  }

  UserDictionary::Entry word;
  if (!add) {
    // Preserve locale and unknown fields.
    word = dictionary.entries(edit.word_index);
  }
  word.set_key(ud::NormalizeReading(WideToUtf8(edit.reading)));
  word.set_value(WideToUtf8(edit.word));
  word.set_comment(WideToUtf8(edit.comment));
  word.set_pos(static_cast<UserDictionary::PosType>(edit.pos));
  if (!ud::ValidateEntry(word).ok() || !ud::IsValidReading(word.key())) {
    return kDictionaryInvalid;
  }
  for (int i = 0; i < dictionary.entries_size(); ++i) {
    if (!add && i == edit.word_index) {
      continue;
    }
    const auto& other = dictionary.entries(i);
    if (other.value() == word.value() && other.pos() == word.pos() &&
        other.locale() == word.locale() &&
        ud::NormalizeReading(other.key()) == word.key()) {
      return kDictionaryDuplicate;
    }
  }
  *(add ? dictionary.add_entries()
        : dictionary.mutable_entries(edit.word_index)) = std::move(word);
  return kDictionaryOk;
}

SumiDictionaryStatus ApplyEdit(const SumiDictionaryEditV1& edit,
                              UserDictionaryStorage& storage,
                              uint64_t& selected) {
  if (edit.action == SumiDictionaryAction::kCreate) {
    if (edit.dictionary_name == nullptr) {
      return kDictionaryInvalid;
    }
    const auto id = storage.CreateDictionary(WideToUtf8(edit.dictionary_name));
    if (!id.ok()) {
      return EditStatus(id.status());
    }
    selected = *id;
    return kDictionaryOk;
  }

  auto* dictionary = storage.GetUserDictionary(edit.dictionary_id);
  if (dictionary == nullptr || Revision(*dictionary) != edit.expected_revision) {
    return kDictionaryConflict;
  }
  selected = edit.dictionary_id;
  switch (edit.action) {
    case SumiDictionaryAction::kRename:
      return edit.dictionary_name == nullptr
                 ? kDictionaryInvalid
                 : EditStatus(storage.RenameDictionary(
                       selected, WideToUtf8(edit.dictionary_name)));
    case SumiDictionaryAction::kDelete:
      selected = 0;
      return EditStatus(storage.DeleteDictionary(edit.dictionary_id));
    case SumiDictionaryAction::kAddWord:
    case SumiDictionaryAction::kEditWord:
    case SumiDictionaryAction::kDeleteWord:
      return EditWord(edit, *dictionary);
    default:
      return kDictionaryInvalid;
  }
}

}  // namespace

SumiDictionaryStatus SumiReadUserDictionaryV1(
    uint64_t dictionary_id, const wchar_t* query, uint32_t offset,
    const SumiDictionaryVisitorV1* visitor, SumiDictionaryPageV1* page) noexcept {
  if (query == nullptr || visitor == nullptr || page == nullptr ||
      visitor->dictionary == nullptr || visitor->word == nullptr) {
    return kDictionaryInvalid;
  }
  try {
    auto storage = OpenStorage();
    if (storage == nullptr) {
      return kDictionaryUnavailable;
    }
    if (!LoadStorage(*storage)) {
      return kDictionaryReadFailed;
    }
    *page = {};
    const UserDictionary* selected = nullptr;
    for (const auto& dictionary : storage->GetProto().dictionaries()) {
      if (selected == nullptr || dictionary.id() == dictionary_id) {
        selected = &dictionary;
      }
      if (!visitor->dictionary(visitor->context, dictionary.id(),
                               Utf8ToWide(dictionary.name()).c_str())) {
        return kDictionaryUnavailable;
      }
    }
    if (selected == nullptr) {
      return kDictionaryOk;
    }
    page->dictionary_id = selected->id();
    page->revision = Revision(*selected);
    const std::string text = WideToUtf8(query);
    const std::string normalized = ud::NormalizeReading(text);
    for (int i = 0; i < selected->entries_size(); ++i) {
      const auto& entry = selected->entries(i);
      if (!text.empty() &&
          entry.value().find(text) == std::string::npos &&
          ud::NormalizeReading(entry.key()).find(normalized) == std::string::npos) {
        continue;
      }
      const uint32_t match = page->total_matches++;
      if (match >= offset && match - offset < kSumiDictionaryPageSize &&
          !visitor->word(visitor->context, i, entry.pos(),
                         Utf8ToWide(entry.key()).c_str(),
                         Utf8ToWide(entry.value()).c_str(),
                         Utf8ToWide(entry.comment()).c_str())) {
        return kDictionaryUnavailable;
      }
    }
    return kDictionaryOk;
  } catch (...) {
    return kDictionaryUnavailable;
  }
}

SumiDictionaryStatus SumiEditUserDictionaryV1(
    const SumiDictionaryEditV1* edit, uint64_t* selected_id) noexcept {
  if (edit == nullptr || selected_id == nullptr) {
    return kDictionaryInvalid;
  }
  try {
    auto storage = OpenStorage();
    if (storage == nullptr) {
      return kDictionaryUnavailable;
    }
    if (!storage->Lock()) {
      return kDictionaryLocked;
    }
    if (!LoadStorage(*storage)) {
      return kDictionaryReadFailed;
    }
    uint64_t next_id = 0;
    const auto edit_status = ApplyEdit(*edit, *storage, next_id);
    if (edit_status != kDictionaryOk) {
      return edit_status;
    }
    const auto write = storage->Save();
    // Storage's size warning is returned after a successful atomic rename.
    const bool size_warning = absl::IsResourceExhausted(write);
    if (!write.ok() && !size_warning) {
      return kDictionaryWriteFailed;
    }
    *selected_id = next_id;
    storage.reset();  // Release the file lock before issuing IPC.
    if (!sumi::settings::RequestUserDictionaryReload()) {
      return kDictionarySavedReloadPending;
    }
    return size_warning ? kDictionarySavedSizeWarning : kDictionaryOk;
  } catch (...) {
    return kDictionaryUnavailable;
  }
}

SumiDictionaryStatus SumiVisitDictionaryPosV1(
    bool (*visit)(void*, int32_t, const wchar_t*) noexcept, void* context) noexcept {
  if (visit == nullptr) {
    return kDictionaryInvalid;
  }
  try {
    for (int32_t i = UserDictionary::PosType_MIN;
         i <= UserDictionary::PosType_MAX; ++i) {
      if (!UserDictionary::PosType_IsValid(i)) {
        continue;
      }
      const auto name = mozc::dictionary::UserPos::GetStringPosType(
          static_cast<UserDictionary::PosType>(i));
      if (!visit(context, i, Utf8ToWide(name).c_str())) {
        return kDictionaryUnavailable;
      }
    }
    return kDictionaryOk;
  } catch (...) {
    return kDictionaryUnavailable;
  }
}
