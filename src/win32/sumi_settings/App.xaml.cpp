// Sumi-specific code. See LICENSE-SUMI.md.
#include "pch.h"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>

#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "preview_paths.h"

namespace winrt::SumiSettings::implementation {
namespace {

#if !defined(SUMI_IME_PREVIEW)
handle StartPreviewServer() {
  const auto directory = sumi::settings::ModuleDirectory(nullptr);
  if (!directory.is_absolute()) {
    return {};
  }
  const auto server = directory / sumi::settings::kPreviewServerName;
  handle job{::CreateJobObjectW(nullptr, nullptr)};
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job || !::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                        &limits, sizeof(limits))) {
    return {};
  }
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info{};
  if (!::CreateProcessW(server.c_str(), nullptr, nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr,
                        directory.c_str(), &startup, &info)) {
    return {};
  }
  const handle process{info.hProcess};
  const handle thread{info.hThread};
  if (!::AssignProcessToJobObject(job.get(), process.get()) ||
      ::ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
    // This is the child we just created. Never terminate an existing IME
    // process or leave a preview child running outside the owning job.
    ::TerminateProcess(process.get(), 1);
    return {};
  }
  return job;
}
#endif

bool CheckWindowRequested() {
  int count = 0;
  wchar_t** args = ::CommandLineToArgvW(::GetCommandLineW(), &count);
  const bool requested =
      args != nullptr && count == 2 &&
      std::wstring_view(args[1]) == L"--check-window";
  ::LocalFree(args);
  return requested;
}

void CheckDictionaryLayout(Microsoft::UI::Xaml::FrameworkElement const& root) {
  using Microsoft::UI::Xaml::FrameworkElement;
  using Microsoft::UI::Xaml::Visibility;
  using Microsoft::UI::Xaml::Controls::ScrollViewer;
  const auto viewport = root.FindName(L"DictionaryPage").as<ScrollViewer>();
  const auto body = root.FindName(L"DictionaryContent").as<FrameworkElement>();
  const auto search = root.FindName(L"DictionarySearch").as<FrameworkElement>();
  viewport.Visibility(Visibility::Visible);
  // Test the real scroll-view template without showing the window or reading
  // a live dictionary. Widths are the available space after the sidebar.
  constexpr float height = 460;
  for (const float width : {880.0f, 360.0f, 1100.0f}) {
    viewport.Measure({width, height});
    viewport.Arrange({0, 0, width, height});
    const double left = body.TransformToVisual(viewport).TransformPoint({}).X;
    const double right = width - left - body.ActualWidth();
    const double search_left =
        search.TransformToVisual(viewport).TransformPoint({}).X;
    if (body.ActualWidth() + 1 < std::min<double>(body.MaxWidth(), width) ||
        left < -1 || right < -1 || std::abs(left - right) > 1 ||
        search.ActualWidth() <= 0 ||
        search_left + search.ActualWidth() > width + 1) {
      std::fprintf(stderr,
                   "Dictionary at %.0f DIP: margins %.1f and %.1f\n",
                   width, left, right);
      winrt::throw_hresult(E_BOUNDS);
    }
  }
}

}  // namespace

App::App() : check_window_(CheckWindowRequested()) {
  if (check_window_) {
    // Report a failed smoke test as process failure, not a desktop popup.
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  }
  InitializeComponent();
}

void App::OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&) {
  window_ = winrt::make<MainWindow>();
  if (check_window_) {
    // Exercise the real XAML resources/controls without taking focus.
    if (!window_.Content()) {
      winrt::throw_hresult(E_FAIL);
    }
    const HWND hwnd =
        winrt::Microsoft::UI::GetWindowFromWindowId(window_.AppWindow().Id());
    winrt::check_bool(::AreDpiAwarenessContextsEqual(
        ::GetWindowDpiAwarenessContext(hwnd),
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    CheckDictionaryLayout(window_.Content().as<Microsoft::UI::Xaml::FrameworkElement>());
    window_.Close();
    Exit();
    return;
  }
#if !defined(SUMI_IME_PREVIEW)
  preview_job_ = StartPreviewServer();
  window_.Closed([weak = get_weak()](auto const&, auto const&) {
    if (auto app = weak.get()) {
      app->preview_job_.close();
    }
  });
#endif
  window_.Activate();
}

}  // namespace winrt::SumiSettings::implementation
