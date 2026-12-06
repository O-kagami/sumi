// Sumi-specific code. See LICENSE-SUMI.md.
#include "pch.h"

#include <shellapi.h>

#include <array>

#include "MainWindow.xaml.h"

namespace winrt::SumiSettings::implementation {

using Microsoft::UI::Xaml::RoutedEventArgs;
using Windows::Foundation::IInspectable;

void MainWindow::OnStartDiagnostics(IInspectable const&,
                                    RoutedEventArgs const&) {
  RunDiagnostics(DiagnosticAction::kStart);
}

void MainWindow::OnStopDiagnostics(IInspectable const&,
                                   RoutedEventArgs const&) {
  RunDiagnostics(DiagnosticAction::kStop);
}

void MainWindow::OnOpenDiagnostics(IInspectable const&,
                                   RoutedEventArgs const&) {
  RunDiagnostics(DiagnosticAction::kOpenFolder);
}

fire_and_forget MainWindow::RunDiagnostics(DiagnosticAction action) {
  if (diagnostics_busy_) {
    co_return;
  }
  const auto weak = get_weak();
  const apartment_context ui;
  diagnostics_busy_ = true;
  StartDiagnosticsButton().IsEnabled(false);
  StopDiagnosticsButton().IsEnabled(false);
  OpenDiagnosticsButton().IsEnabled(false);

  co_await resume_background();
  const HMODULE module = BackendModule();
  const auto read = reinterpret_cast<decltype(&SumiReadDiagnosticLogV1)>(
      module ? ::GetProcAddress(module, "SumiReadDiagnosticLogV1") : nullptr);
  const auto set = reinterpret_cast<decltype(&SumiSetDiagnosticLogV1)>(
      module ? ::GetProcAddress(module, "SumiSetDiagnosticLogV1") : nullptr);
  std::array<wchar_t, MAX_PATH> directory{};
  int32_t recording = 0;
  int32_t has_log = 0;
  const bool changing =
      action == DiagnosticAction::kStart || action == DiagnosticAction::kStop;
  const HRESULT change =
      changing && set ? set(action == DiagnosticAction::kStart) : S_OK;
  const HRESULT state = read && set
                            ? read(&recording, &has_log, directory.data(),
                                   static_cast<uint32_t>(directory.size()))
                            : E_NOTIMPL;
  co_await ui;

  auto window = weak.get();
  if (!window) {
    co_return;
  }
  window->diagnostics_busy_ = false;
  const bool available = SUCCEEDED(state);
  window->StartDiagnosticsButton().IsEnabled(available && !recording);
  window->StopDiagnosticsButton().IsEnabled(available && recording);
  window->OpenDiagnosticsButton().IsEnabled(available && !recording && has_log);
  if (FAILED(change)) {
    window->DiagnosticsStatus().Text(
        action == DiagnosticAction::kStart
            ? L"記録を開始できませんでした。"
            : L"記録を停止できませんでした。ログを開いているアプリを閉じて、も"
              L"う一度お試しください。");
  } else if (!available) {
    window->DiagnosticsStatus().Text(L"診断ログの状態を読み込めませんでした。");
  } else if (recording) {
    window->DiagnosticsStatus().Text(
        L"記録中です。入力先のアプリで問題を再現してください。");
  } else if (action == DiagnosticAction::kOpenFolder && has_log &&
             reinterpret_cast<INT_PTR>(
                 ::ShellExecuteW(nullptr, L"open", directory.data(), nullptr,
                                 nullptr, SW_SHOWNORMAL)) <= 32) {
    window->DiagnosticsStatus().Text(L"ログのフォルダーを開けませんでした。");
  } else {
    window->DiagnosticsStatus().Text(
        has_log ? L"記録は停止中です。ログは taskbar.log に保存されています。"
                : L"記録はオフです。");
  }
}

}  // namespace winrt::SumiSettings::implementation
