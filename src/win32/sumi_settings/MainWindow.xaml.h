// Sumi-specific code. See LICENSE-SUMI.md.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>

#include "../../config/sumi_input_modes.h"
#include "MainWindow.g.h"
#include "dictionary_backend.h"
#include "settings_backend.h"

namespace winrt::SumiSettings::implementation {

struct MainWindow : MainWindowT<MainWindow> {
  MainWindow();

  void OnEdited(Windows::Foundation::IInspectable const&,
                Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnHalfAsciiGroupToggled(Windows::Foundation::IInspectable const&,
                               Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnFontChanged(Windows::Foundation::IInspectable const&,
                     Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
  void OnFontWeightChanged(
      Windows::Foundation::IInspectable const&,
      Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
  void OnSizeChanged(
      Windows::Foundation::IInspectable const&,
      Microsoft::UI::Xaml::Controls::Primitives::RangeBaseValueChangedEventArgs const&);
  void OnUnderlineWeightChanged(
      Windows::Foundation::IInspectable const&,
      Microsoft::UI::Xaml::Controls::Primitives::RangeBaseValueChangedEventArgs const&);
  void OnHiraganaLineStyleChanged(
      Windows::Foundation::IInspectable const&,
      Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
  void OnRetrySave(Windows::Foundation::IInspectable const&,
                   Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnExportSettings(Windows::Foundation::IInspectable const&,
                        Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnRestoreSettings(Windows::Foundation::IInspectable const&,
                         Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnStartDiagnostics(Windows::Foundation::IInspectable const&,
                          Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnStopDiagnostics(Windows::Foundation::IInspectable const&,
                         Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnOpenDiagnostics(Windows::Foundation::IInspectable const&,
                         Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnDictionaryChanged(Windows::Foundation::IInspectable const&,
                           Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
  void OnDictionaryWordChanged(Windows::Foundation::IInspectable const&,
                               Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
  void OnDictionarySearch(
      Microsoft::UI::Xaml::Controls::AutoSuggestBox const&,
      Microsoft::UI::Xaml::Controls::AutoSuggestBoxQuerySubmittedEventArgs const&);
  void OnDictionaryPage(Windows::Foundation::IInspectable const&,
                        Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnReloadDictionary(Windows::Foundation::IInspectable const&,
                          Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnBeginDictionaryEdit(Windows::Foundation::IInspectable const&,
                             Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnSaveDictionaryEdit(Windows::Foundation::IInspectable const&,
                            Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnCancelDictionaryEdit(Windows::Foundation::IInspectable const&,
                              Microsoft::UI::Xaml::RoutedEventArgs const&);
  void OnDeleteDictionaryItem(Windows::Foundation::IInspectable const&,
                              Microsoft::UI::Xaml::RoutedEventArgs const&);

 private:
  static HMODULE BackendModule();
  void OnSectionChanged(
      Microsoft::UI::Xaml::Controls::NavigationView const&,
      Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const&);
  fire_and_forget RunOperation(bool save);
  SumiSettingsEditV11 GetEdit();
  const SumiSettingsSnapshotV4& SavedCoreSettings() const {
    return saved_.base.base.base.base.base;
  }
  fire_and_forget RunBackup(bool restore);
  enum class DiagnosticAction { kRead, kStart, kStop, kOpenFolder };
  fire_and_forget RunDiagnostics(DiagnosticAction action);
  std::array<Microsoft::UI::Xaml::Controls::ToggleSwitch,
             mozc::config::kSumiInputModeCount> InputModeOptions();
  bool CanSave();
  void QueueSave();
  void RefreshRetryTimer();
  void RefreshControls();
  bool FinishPendingClose(bool can_close);

  struct DictionaryWordRow {
    uint32_t index;
    int32_t pos;
    std::wstring reading;
    std::wstring word;
    std::wstring comment;
  };
  struct DictionarySnapshot {
    SumiDictionaryStatus status = kDictionaryUnavailable;
    SumiDictionaryPageV1 page{};
    std::vector<std::pair<uint64_t, std::wstring>> dictionaries;
    std::vector<DictionaryWordRow> words;
    std::vector<std::pair<int32_t, std::wstring>> parts_of_speech;
  };
  static DictionarySnapshot ReadDictionary(uint64_t id, const std::wstring& query,
                                           uint32_t offset);
  fire_and_forget LoadDictionary(uint64_t id, std::wstring query, uint32_t offset);
  fire_and_forget SaveDictionary(SumiDictionaryAction action);
  fire_and_forget ConfirmDictionaryDelete(SumiDictionaryAction action);
  void ShowDictionary(DictionarySnapshot result, std::wstring query,
                      uint32_t offset);
  void RefreshDictionaryControls();
  void CloseDictionaryEditor();
  const DictionaryWordRow* SelectedDictionaryWord();

  Microsoft::UI::Dispatching::DispatcherQueueTimer retry_timer_{nullptr};
  Microsoft::UI::Dispatching::DispatcherQueueTimer save_timer_{nullptr};
  SumiSettingsSnapshotV11 saved_{};
  bool active_ = false;
  bool connected_ = false;
  bool busy_ = false;
  bool updating_controls_ = false;
  bool save_needs_retry_ = false;
  bool close_requested_ = false;
  bool diagnostics_busy_ = false;
  DictionarySnapshot dictionary_;
  std::wstring dictionary_query_;
  uint32_t dictionary_offset_ = 0;
  std::optional<SumiDictionaryAction> dictionary_edit_;
  bool dictionary_busy_ = false;
};

}  // namespace winrt::SumiSettings::implementation

namespace winrt::SumiSettings::factory_implementation {

struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};

}  // namespace winrt::SumiSettings::factory_implementation
