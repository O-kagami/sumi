// Sumi-specific code. See LICENSE-SUMI.md.
#include "pch.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "MainWindow.xaml.h"

namespace winrt::SumiSettings::implementation {
namespace {

using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using Windows::Foundation::IInspectable;

bool IsSaved(SumiDictionaryStatus status) {
  return status == kDictionaryOk || status == kDictionarySavedReloadPending ||
         status == kDictionarySavedSizeWarning;
}

const wchar_t* DictionaryMessage(SumiDictionaryStatus status) {
  switch (status) {
    case kDictionaryOk:
      return L"辞書を保存しました。";
    case kDictionaryConflict:
      return L"別の操作で辞書が変更されました。編集中なら取り消し、"
             L"「再読み込み」で最新の辞書を確認してください。";
    case kDictionaryLocked:
      return L"辞書は使用中です。少し待ってからもう一度お試しください。";
    case kDictionaryReadFailed:
      return L"辞書を読み込めませんでした。既存の辞書は変更していません。";
    case kDictionaryWriteFailed:
      return L"辞書を保存できませんでした。入力内容を確認して再試行してください。";
    case kDictionaryInvalid:
      return L"辞書名、読み、単語、品詞を確認してください。"
             L"読みには、ひらがな・カタカナ・半角英数字などを使えます。";
    case kDictionaryDuplicate:
      return L"同じ名前の辞書、または同じ読み・単語・品詞の登録が既にあります。";
    case kDictionaryFull:
      return L"辞書または単語の登録数が上限に達しました。";
    case kDictionarySavedReloadPending:
      return L"辞書は保存されましたが、変換サーバーへの反映を確認できませんでした。";
    case kDictionarySavedSizeWarning:
      return L"辞書は保存されました。ファイルが大きいため、不要な単語の整理をおすすめします。";
    default:
      return L"辞書機能を利用できません。Sumi と設定アプリの版を確認してください。";
  }
}

bool EditsName(SumiDictionaryAction action) {
  return action == SumiDictionaryAction::kCreate ||
         action == SumiDictionaryAction::kRename;
}

}  // namespace

MainWindow::DictionarySnapshot MainWindow::ReadDictionary(
    uint64_t id, const std::wstring& query, uint32_t offset) {
  DictionarySnapshot snapshot;
  const HMODULE module = BackendModule();
  if (module == nullptr) {
    return snapshot;
  }
  const auto read = reinterpret_cast<decltype(&SumiReadUserDictionaryV1)>(
      ::GetProcAddress(module, "SumiReadUserDictionaryV1"));
  const auto pos = reinterpret_cast<decltype(&SumiVisitDictionaryPosV1)>(
      ::GetProcAddress(module, "SumiVisitDictionaryPosV1"));
  if (read == nullptr || pos == nullptr) {
    return snapshot;
  }
  const SumiDictionaryVisitorV1 visitor{
      &snapshot,
      [](void* context, uint64_t id, const wchar_t* name) noexcept {
        try {
          static_cast<DictionarySnapshot*>(context)->dictionaries.emplace_back(
              id, name);
          return true;
        } catch (...) {
          return false;
        }
      },
      [](void* context, uint32_t index, int32_t pos, const wchar_t* reading,
         const wchar_t* value, const wchar_t* comment) noexcept {
        try {
          static_cast<DictionarySnapshot*>(context)->words.push_back(
              {index, pos, reading, value, comment});
          return true;
        } catch (...) {
          return false;
        }
      }};
  snapshot.status = read(id, query.c_str(), offset, &visitor, &snapshot.page);
  if (snapshot.status != kDictionaryOk) {
    return snapshot;
  }
  snapshot.status = pos(
      [](void* context, int32_t pos, const wchar_t* name) noexcept {
        try {
          static_cast<DictionarySnapshot*>(context)->parts_of_speech.emplace_back(
              pos, name);
          return true;
        } catch (...) {
          return false;
        }
      },
      &snapshot);
  return snapshot;
}

fire_and_forget MainWindow::LoadDictionary(uint64_t id, std::wstring query,
                                         uint32_t offset) {
  if (dictionary_busy_) {
    co_return;
  }
  const auto lifetime = get_strong();
  const apartment_context ui;
  dictionary_busy_ = true;
  RefreshDictionaryControls();
  DictionaryStatusText().Text(L"辞書を読み込んでいます…");

  co_await resume_background();
  auto result = ReadDictionary(id, query, offset);
  if (result.status == kDictionaryOk &&
      (offset >= result.page.total_matches || result.page.dictionary_id != id) &&
      offset != 0) {
    offset = 0;
    result = ReadDictionary(id, query, offset);
  }
  co_await ui;

  ShowDictionary(std::move(result), std::move(query), offset);
  dictionary_busy_ = false;
  if (!FinishPendingClose(true)) {
    RefreshDictionaryControls();
  }
}

void MainWindow::ShowDictionary(DictionarySnapshot snapshot, std::wstring query,
                                uint32_t offset) {
  // While busy, selection events from replacing list sources are ignored.
  dictionary_ = std::move(snapshot);
  dictionary_query_ = std::move(query);
  dictionary_offset_ = offset;
  auto names = single_threaded_vector<IInspectable>();
  auto words = single_threaded_vector<IInspectable>();
  auto parts = single_threaded_vector<IInspectable>();
  int32_t selected = -1;
  if (dictionary_.status == kDictionaryOk) {
    for (const auto& [id, name] : dictionary_.dictionaries) {
      if (id == dictionary_.page.dictionary_id) {
        selected = static_cast<int32_t>(names.Size());
      }
      names.Append(box_value(hstring{name}));
    }
    for (const auto& [id, label] : dictionary_.parts_of_speech) {
      parts.Append(box_value(hstring{label}));
    }
    for (const auto& row : dictionary_.words) {
      std::wstring label = row.word + L"　—　" + row.reading;
      const auto pos = std::ranges::find(
          dictionary_.parts_of_speech, row.pos,
          &std::pair<int32_t, std::wstring>::first);
      if (pos != dictionary_.parts_of_speech.end()) {
        label += L"　（" + pos->second + L"）";
      }
      words.Append(box_value(hstring{label}));
    }
  }
  DictionaryPicker().ItemsSource(names);
  DictionaryPicker().SelectedIndex(selected);
  DictionaryWords().ItemsSource(words);
  DictionaryPos().ItemsSource(parts);
  const uint32_t total = dictionary_.page.total_matches;
  DictionaryCount().Text(
      dictionary_.status != kDictionaryOk ? hstring{} :
      total == 0 ? hstring{L"0 件"} :
      hstring{std::to_wstring(offset + 1) + L"–" +
              std::to_wstring(offset + words.Size()) + L" / " +
              std::to_wstring(total) + L" 件"});
  DictionaryStatusText().Text(
      dictionary_.status != kDictionaryOk ? DictionaryMessage(dictionary_.status) :
      selected < 0 ? L"ユーザー辞書はまだありません。" :
      total == 0 && dictionary_query_.empty() ? L"この辞書には単語がありません。" :
      total == 0 ? L"一致する単語がありません。" : L"");
}

const MainWindow::DictionaryWordRow* MainWindow::SelectedDictionaryWord() {
  const auto index = DictionaryWords().SelectedIndex();
  return index >= 0 && static_cast<size_t>(index) < dictionary_.words.size()
             ? &dictionary_.words[index]
             : nullptr;
}

void MainWindow::RefreshDictionaryControls() {
  const bool ready = !dictionary_busy_ && dictionary_.status == kDictionaryOk;
  const bool editing = dictionary_edit_.has_value();
  const bool browse = ready && !editing;
  const bool has_dictionary = dictionary_.page.dictionary_id != 0;
  const bool selected = SelectedDictionaryWord() != nullptr;
  DictionaryPicker().IsEnabled(browse && has_dictionary);
  DictionarySearch().IsEnabled(browse && has_dictionary);
  DictionaryWords().IsEnabled(browse);
  NewDictionaryButton().IsEnabled(browse);
  RenameDictionaryButton().IsEnabled(browse && has_dictionary);
  DeleteDictionaryButton().IsEnabled(browse && has_dictionary);
  AddWordButton().IsEnabled(browse && has_dictionary);
  EditWordButton().IsEnabled(browse && selected);
  DeleteWordButton().IsEnabled(browse && selected);
  ReloadDictionaryButton().IsEnabled(!dictionary_busy_ && !editing);
  CreateFirstDictionary().Visibility(ready && !has_dictionary && !editing
                                         ? Visibility::Visible
                                         : Visibility::Collapsed);
  PrevDictionaryPage().IsEnabled(browse && dictionary_offset_ != 0);
  NextDictionaryPage().IsEnabled(
      browse && dictionary_offset_ + kSumiDictionaryPageSize <
                    dictionary_.page.total_matches);
  DictionaryName().IsEnabled(ready);
  DictionaryReading().IsEnabled(ready);
  DictionaryWord().IsEnabled(ready);
  DictionaryPos().IsEnabled(ready);
  DictionaryComment().IsEnabled(ready);
  SaveDictionaryButton().IsEnabled(ready && editing);
  CancelDictionaryButton().IsEnabled(!dictionary_busy_ && editing);
}

void MainWindow::OnDictionaryChanged(IInspectable const&,
                                     SelectionChangedEventArgs const&) {
  const auto index = DictionaryPicker().SelectedIndex();
  if (!dictionary_busy_ && index >= 0 &&
      static_cast<size_t>(index) < dictionary_.dictionaries.size()) {
    LoadDictionary(dictionary_.dictionaries[index].first, dictionary_query_, 0);
  }
}

void MainWindow::OnDictionaryWordChanged(IInspectable const&,
                                         SelectionChangedEventArgs const&) {
  if (!dictionary_busy_) {
    RefreshDictionaryControls();
  }
}

void MainWindow::OnDictionarySearch(AutoSuggestBox const&,
                                    AutoSuggestBoxQuerySubmittedEventArgs const& args) {
  LoadDictionary(dictionary_.page.dictionary_id, std::wstring{args.QueryText()}, 0);
}

void MainWindow::OnDictionaryPage(IInspectable const& sender,
                                  RoutedEventArgs const&) {
  const auto offset = sender == PrevDictionaryPage()
                          ? dictionary_offset_ - kSumiDictionaryPageSize
                          : dictionary_offset_ + kSumiDictionaryPageSize;
  LoadDictionary(dictionary_.page.dictionary_id, dictionary_query_, offset);
}

void MainWindow::OnReloadDictionary(IInspectable const&, RoutedEventArgs const&) {
  LoadDictionary(dictionary_.page.dictionary_id, dictionary_query_, dictionary_offset_);
}

void MainWindow::OnBeginDictionaryEdit(IInspectable const& sender,
                                       RoutedEventArgs const&) {
  if (dictionary_busy_ || dictionary_edit_) {
    return;
  }
  const auto action = (sender == NewDictionaryButton() ||
                       sender == CreateFirstDictionary())
                          ? SumiDictionaryAction::kCreate
                      : sender == RenameDictionaryButton()
                          ? SumiDictionaryAction::kRename
                      : sender == AddWordButton()
                          ? SumiDictionaryAction::kAddWord
                          : SumiDictionaryAction::kEditWord;
  const auto* row = action == SumiDictionaryAction::kEditWord
                        ? SelectedDictionaryWord()
                        : nullptr;
  if (action == SumiDictionaryAction::kEditWord && row == nullptr) {
    return;
  }
  dictionary_edit_ = action;
  DictionaryStatusText().Text(L"");
  DictionaryName().Visibility(EditsName(action) ? Visibility::Visible : Visibility::Collapsed);
  DictionaryWordFields().Visibility(EditsName(action) ? Visibility::Collapsed : Visibility::Visible);
  DictionaryEditTitle().Text(
      action == SumiDictionaryAction::kCreate ? L"辞書を作成" :
      action == SumiDictionaryAction::kRename ? L"辞書名を変更" :
      action == SumiDictionaryAction::kAddWord ? L"単語を追加" : L"単語を編集");
  if (action == SumiDictionaryAction::kRename) {
    DictionaryName().Text(unbox_value<hstring>(DictionaryPicker().SelectedItem()));
  } else {
    DictionaryName().Text(L"");
  }
  DictionaryReading().Text(row == nullptr ? hstring{} : hstring{row->reading});
  DictionaryWord().Text(row == nullptr ? hstring{} : hstring{row->word});
  DictionaryComment().Text(row == nullptr ? hstring{} : hstring{row->comment});
  const auto pos = std::ranges::find(
      dictionary_.parts_of_speech, row == nullptr ? kSumiDictionaryDefaultPos : row->pos,
      &std::pair<int32_t, std::wstring>::first);
  DictionaryPos().SelectedIndex(
      pos == dictionary_.parts_of_speech.end()
          ? -1 : static_cast<int32_t>(pos - dictionary_.parts_of_speech.begin()));
  DictionaryEditor().Visibility(Visibility::Visible);
  RefreshDictionaryControls();
  (EditsName(action) ? DictionaryName() : DictionaryReading()).Focus(FocusState::Programmatic);
}

void MainWindow::CloseDictionaryEditor() {
  dictionary_edit_.reset();
  DictionaryEditor().Visibility(Visibility::Collapsed);
}

void MainWindow::OnCancelDictionaryEdit(IInspectable const&, RoutedEventArgs const&) {
  CloseDictionaryEditor();
  RefreshDictionaryControls();
}

void MainWindow::OnSaveDictionaryEdit(IInspectable const&, RoutedEventArgs const&) {
  if (dictionary_edit_) {
    SaveDictionary(*dictionary_edit_);
  }
}

void MainWindow::OnDeleteDictionaryItem(IInspectable const& sender,
                                        RoutedEventArgs const&) {
  ConfirmDictionaryDelete(sender == DeleteDictionaryButton()
                               ? SumiDictionaryAction::kDelete
                               : SumiDictionaryAction::kDeleteWord);
}

fire_and_forget MainWindow::ConfirmDictionaryDelete(SumiDictionaryAction action) {
  if (dictionary_busy_ || dictionary_edit_) {
    co_return;
  }
  const auto lifetime = get_strong();
  dictionary_busy_ = true;
  RefreshDictionaryControls();
  const bool dictionary = action == SumiDictionaryAction::kDelete;
  ContentDialog dialog;
  dialog.XamlRoot(DictionaryPage().XamlRoot());
  dialog.Title(box_value(dictionary ? L"辞書を削除しますか？" : L"単語を削除しますか？"));
  dialog.Content(box_value(dictionary ? L"この辞書と、登録されている単語が削除されます。"
                                     : L"選択中の単語をこの辞書から削除します。"));
  dialog.PrimaryButtonText(L"削除");
  dialog.CloseButtonText(L"キャンセル");
  dialog.DefaultButton(ContentDialogButton::Close);
  const auto result = co_await dialog.ShowAsync();
  dictionary_busy_ = false;
  if (FinishPendingClose(true)) {
    co_return;
  }
  if (result == ContentDialogResult::Primary) {
    SaveDictionary(action);
  } else {
    RefreshDictionaryControls();
  }
}

fire_and_forget MainWindow::SaveDictionary(SumiDictionaryAction action) {
  if (dictionary_busy_ || dictionary_.status != kDictionaryOk) {
    co_return;
  }
  const auto lifetime = get_strong();
  const apartment_context ui;
  const auto name = DictionaryName().Text();
  const auto reading = DictionaryReading().Text();
  const auto word = DictionaryWord().Text();
  const auto comment = DictionaryComment().Text();
  const auto pos_index = DictionaryPos().SelectedIndex();
  const int32_t pos =
      pos_index >= 0 && static_cast<size_t>(pos_index) < dictionary_.parts_of_speech.size()
          ? dictionary_.parts_of_speech[pos_index].first
          : -1;
  const auto* row = SelectedDictionaryWord();
  if ((action == SumiDictionaryAction::kEditWord ||
       action == SumiDictionaryAction::kDeleteWord) && row == nullptr) {
    co_return;
  }
  const SumiDictionaryEditV1 edit{
      action, dictionary_.page.dictionary_id, dictionary_.page.revision,
      row == nullptr ? 0 : row->index, pos, name.c_str(),
      reading.c_str(), word.c_str(), comment.c_str()};
  const std::wstring query = EditsName(action) || action == SumiDictionaryAction::kAddWord ||
                                     action == SumiDictionaryAction::kDelete
                                 ? L"" : dictionary_query_;
  dictionary_busy_ = true;
  RefreshDictionaryControls();
  DictionaryStatusText().Text(L"辞書を保存しています…");

  co_await resume_background();
  const auto module = BackendModule();
  const auto write = module != nullptr
                         ? reinterpret_cast<decltype(&SumiEditUserDictionaryV1)>(
                               ::GetProcAddress(module, "SumiEditUserDictionaryV1"))
                         : nullptr;
  uint64_t selected = 0;
  const auto status = write == nullptr ? kDictionaryUnavailable : write(&edit, &selected);
  DictionarySnapshot snapshot;
  if (IsSaved(status)) {
    snapshot = ReadDictionary(selected, query, 0);
  }
  co_await ui;

  if (IsSaved(status)) {
    CloseDictionaryEditor();
    DictionarySearch().Text(hstring{query});
    ShowDictionary(std::move(snapshot), query, 0);
  }
  DictionaryStatusText().Text(
      IsSaved(status) && dictionary_.status != kDictionaryOk
          ? L"辞書は保存されましたが、一覧を読み込めませんでした。「再読み込み」をお試しください。"
          : DictionaryMessage(status));
  dictionary_busy_ = false;
  if (!FinishPendingClose(IsSaved(status))) {
    RefreshDictionaryControls();
  }
}

}  // namespace winrt::SumiSettings::implementation
