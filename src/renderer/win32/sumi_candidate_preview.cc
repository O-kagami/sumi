// Sumi-specific code. See LICENSE-SUMI.md.
// Developer visual check. This only draws synthetic candidates, and never
// registers a TIP or connects to the installed renderer.
#include <windows.h>

#include <dwmapi.h>

#include <array>
#include <string>
#include <string_view>

#include "base/win32/scoped_com.h"
#include "base/win32/winmain.h"
#include "protocol/candidate_window.pb.h"
#include "renderer/renderer_style_handler.h"
#include "renderer/win32/candidate_window.h"
#include "renderer/win32/win32_dpi_util.h"

namespace {

void CALLBACK ClosePreview(HWND window, UINT, UINT_PTR timer, DWORD) {
  ::KillTimer(window, timer);
  ::DestroyWindow(window);
}

}  // namespace

int main(int argc, char* argv[]) {
  using mozc::commands::CandidateWindow;
  using mozc::renderer::RendererStyle;
  using mozc::renderer::RendererStyleHandler;
  using mozc::renderer::win32::GetDpiForPoint;
  bool dark = false;
  bool conversion = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    dark |= arg == "--dark";
    conversion |= arg == "--conversion";
  }
  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const mozc::ScopedCOMInitializer com;
  if (FAILED(com.error_code())) {
    return 1;
  }
  RendererStyle candidate;
  RendererStyleHandler::GetDefaultRendererStyle(&candidate);
  RendererStyle suggestion = candidate;
  // Keep the legacy profile opposite so a regression is visible. Both
  // Sumi main lists should render with the suggestion profile.
  RendererStyleHandler::ApplyCandidateWindowTheme(!dark, &candidate);
  RendererStyleHandler::ApplySumiCandidateWindowTheme(dark, &suggestion);
  RendererStyleHandler::SetRendererWindowStyles(
      candidate, suggestion, {}, /*candidate_corner_radius=*/8,
      mozc::renderer::kSumiCandidateCornerRadiusDip, {}, {});

  mozc::renderer::win32::CandidateWindow window;
  window.UseSumiAppearance();
  if (!window.Create(nullptr)) {
    return 2;
  }
  constexpr POINT origin{40, 40};
  window.UpdateDpi(GetDpiForPoint(origin.x, origin.y));
  CandidateWindow rows;
  rows.set_category(conversion ? mozc::commands::CONVERSION
                               : mozc::commands::SUGGESTION);
  rows.set_display_type(mozc::commands::MAIN);
  if (conversion) {
    rows.set_focused_index(1);
    rows.mutable_footer()->set_index_visible(true);
  }
  const std::array values{"今日は", "今日の予定", "きょう", "京都", "教室"};
  rows.set_size(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    auto* row = rows.add_candidate();
    row->set_id(i);
    row->set_index(i);
    row->set_value(values[i]);
    if (conversion) {
      row->mutable_annotation()->set_shortcut(std::to_string(i + 1));
    }
  }
  window.UpdateLayout(rows);
  DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_NONE;
  BOOL dark_material = FALSE;
  const bool has_mica =
      SUCCEEDED(::DwmGetWindowAttribute(window.m_hWnd, DWMWA_SYSTEMBACKDROP_TYPE,
                                        &backdrop, sizeof(backdrop))) &&
      backdrop == DWMSBT_MAINWINDOW &&
      SUCCEEDED(::DwmGetWindowAttribute(window.m_hWnd,
                                        DWMWA_USE_IMMERSIVE_DARK_MODE,
                                        &dark_material, sizeof(dark_material)));
  const wchar_t* title =
      !has_mica ? L"Sumi candidate preview - fallback"
      : dark_material ? L"Sumi candidate preview - dark Mica"
                      : L"Sumi candidate preview - light Mica";
  ::SetWindowTextW(window.m_hWnd, title);
  if (!window.ShowAt(mozc::Point(origin.x, origin.y), HWND_BOTTOM)) {
    return 3;
  }
  if (!::SetTimer(window.m_hWnd, 1, 90000, ClosePreview)) {
    window.DestroyWindow();
    return 4;
  }
  MSG msg{};
  while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
    ::DispatchMessageW(&msg);
  }
  return 0;
}
