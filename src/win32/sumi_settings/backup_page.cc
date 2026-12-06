// Sumi-specific code. See LICENSE-SUMI.md.
#include "pch.h"

#include <winrt/Microsoft.Windows.Storage.Pickers.h>

#include "MainWindow.xaml.h"

namespace winrt::SumiSettings::implementation {
namespace {

using Microsoft::UI::Xaml::Controls::ContentDialog;
using Microsoft::UI::Xaml::Controls::ContentDialogButton;
using Microsoft::UI::Xaml::Controls::ContentDialogResult;
using Microsoft::UI::Xaml::RoutedEventArgs;
using Microsoft::Windows::Storage::Pickers::FileOpenPicker;
using Microsoft::Windows::Storage::Pickers::FileSavePicker;
using Windows::Foundation::IInspectable;

const wchar_t* BackupMessage(SumiSettingsStatus status, bool restore) {
  switch (status) {
    case kSettingsOk:
      return restore ? L"バックアップから設定を復元しました。"
                     : L"すべての設定を書き出しました。";
    case kSettingsConflict:
      return L"別の操作で設定が変わったため、復元しませんでした。内容を確認して再試行してください。";
    case kSettingsReadFailed:
      return L"選択したファイルを読み込めませんでした。";
    case kSettingsInvalidEdit:
      return L"このファイルは有効な Sumi 設定バックアップではありません。";
    case kSettingsWriteFailed:
      return restore ? L"設定を保存できず、復元できませんでした。"
                     : L"バックアップを書き出せませんでした。保存先と拡張子 (.sumi-settings) を確認してください。";
    default:
      return L"設定に接続できませんでした。Sumi 本体と設定アプリの版を確認してください。";
  }
}

SumiSettingsStatus BackupFile(HMODULE module, bool restore,
                              const wchar_t* path, uint64_t revision) {
  if (module == nullptr) {
    return kSettingsUnavailable;
  }
  if (restore) {
    const auto restore_settings =
        reinterpret_cast<decltype(&SumiRestoreSettingsV1)>(
            ::GetProcAddress(module, "SumiRestoreSettingsV1"));
    return restore_settings ? restore_settings(path, revision)
                            : kSettingsUnavailable;
  }
  const auto export_settings = reinterpret_cast<decltype(&SumiExportSettingsV1)>(
      ::GetProcAddress(module, "SumiExportSettingsV1"));
  return export_settings ? export_settings(path) : kSettingsUnavailable;
}

}  // namespace

void MainWindow::OnExportSettings(IInspectable const&, RoutedEventArgs const&) {
  RunBackup(/*restore=*/false);
}

void MainWindow::OnRestoreSettings(IInspectable const&, RoutedEventArgs const&) {
  RunBackup(/*restore=*/true);
}

fire_and_forget MainWindow::RunBackup(bool restore) {
  if (busy_ || !connected_ || GetEdit().base.base.base.base.base.fields != 0) {
    co_return;
  }
  const auto lifetime = get_strong();
  const apartment_context ui;
  const uint64_t revision = SavedCoreSettings().revision;
  busy_ = true;
  RefreshControls();
  BackupStatus().Text(L"");

  hstring path;
  std::optional<SumiSettingsStatus> status;
  try {
    if (restore) {
      FileOpenPicker picker(AppWindow().Id());
      picker.FileTypeFilter().Append(kSumiSettingsBackupExtension);
      if (auto selected = co_await picker.PickSingleFileAsync()) {
        ContentDialog confirmation;
        confirmation.XamlRoot(BackupPage().XamlRoot());
        confirmation.Title(box_value(L"現在の設定を置き換えますか？"));
        confirmation.Content(
            box_value(L"選んだバックアップですべての Sumi 設定を置き換えます。ユーザー辞書と学習履歴は変わりません。"));
        confirmation.PrimaryButtonText(L"復元する");
        confirmation.CloseButtonText(L"キャンセル");
        confirmation.DefaultButton(ContentDialogButton::Close);
        if (co_await confirmation.ShowAsync() == ContentDialogResult::Primary) {
          path = selected.Path();
        }
      }
    } else {
      FileSavePicker picker(AppWindow().Id());
      picker.SuggestedFileName(L"Sumi settings");
      picker.DefaultFileExtension(kSumiSettingsBackupExtension);
      picker.FileTypeChoices().Insert(
          L"Sumi 設定バックアップ",
          single_threaded_vector<hstring>({kSumiSettingsBackupExtension}));
      if (auto selected = co_await picker.PickSaveFileAsync()) {
        path = selected.Path();
      }
    }
  } catch (const hresult_error&) {
    status = restore ? kSettingsReadFailed : kSettingsWriteFailed;
  }

  if (!path.empty()) {
    BackupStatus().Text(restore ? L"設定を復元しています…" : L"設定を書き出しています…");
    co_await resume_background();
    status = BackupFile(BackendModule(), restore, path.c_str(), revision);
    co_await ui;
  }
  busy_ = false;
  if (status) {
    BackupStatus().Text(BackupMessage(*status, restore));
  }
  if (FinishPendingClose(!restore || !status || status == kSettingsOk)) {
    co_return;
  }
  if (restore && (status == kSettingsOk || status == kSettingsConflict)) {
    RunOperation(/*save=*/false);  // Refresh every control from the server.
  } else {
    RefreshControls();
  }
}

}  // namespace winrt::SumiSettings::implementation
