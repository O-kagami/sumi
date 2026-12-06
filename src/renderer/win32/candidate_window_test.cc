// Sumi-specific code. See LICENSE-SUMI.md.
#include "renderer/win32/candidate_window.h"

#include <wil/resource.h>
#include <windows.h>

#include <cstdint>

#include "base/win32/scoped_com.h"
#include "protocol/candidate_window.pb.h"
#include "renderer/renderer_style_handler.h"
#include "renderer/win32/win32_renderer_util.h"
#include "testing/gunit.h"

namespace mozc::renderer::win32 {
namespace {

class CandidateWindowTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(SUCCEEDED(com_.error_code()));
    // The test must catch use of the old conversion style, even when the
    // installed defaults for prediction and conversion happen to match.
    RendererStyle suggestion;
    RendererStyleHandler::GetDefaultRendererStyle(&suggestion);
    suggestion.set_row_rect_padding(5);
    RendererStyle candidate = suggestion;
    candidate.set_row_rect_padding(30);
    RendererStyleHandler::SetRendererWindowStyles(candidate, suggestion, {},
                                                   6, 6, {}, {});
    window_.set_post_quit_message_on_destroy(false);
    ASSERT_NE(window_.Create(nullptr), nullptr);
  }

  void TearDown() override {
    if (window_.IsWindow()) {
      window_.DestroyWindow();
    }
  }

  ScopedCOMInitializer com_;
  CandidateWindow window_;
};

TEST_F(CandidateWindowTest, MainConversionUsesTheSameListLayoutAsSuggestions) {
  window_.UseSumiAppearance();
  commands::CandidateWindow list;
  list.set_display_type(commands::MAIN);
  list.set_size(2);
  for (int i = 0; i < 2; ++i) {
    auto* candidate = list.add_candidate();
    candidate->set_index(i);
    candidate->set_value("あ");
  }

  for (const uint32_t dpi : {96u, 192u}) {
    SCOPED_TRACE(dpi);
    window_.UpdateDpi(dpi);
    list.set_category(commands::SUGGESTION);
    list.clear_focused_index();
    list.clear_footer();
    for (auto& candidate : *list.mutable_candidate()) {
      candidate.clear_annotation();
    }
    window_.UpdateLayout(list);
    const auto suggestion_row = window_.GetFirstRowInClientCord();
    const auto suggestion_text = window_.GetCandidateColumnInClientCord();
    const auto suggestion_size = window_.GetLayoutSize();
    ASSERT_GT(suggestion_row.Top(), 1);
    EXPECT_TRUE(window_.GetSelectionRectInScreenCord().IsRectEmpty());

    // Moving into active prediction or manual conversion adds a real
    // selection, shortcut labels and a counter, without changing the rows
    // or adding a separate footer bar.
    list.set_focused_index(1);
    list.mutable_footer()->set_index_visible(true);
    list.mutable_candidate(0)->mutable_annotation()->set_shortcut("1");
    list.mutable_candidate(1)->mutable_annotation()->set_shortcut("2");
    for (const auto category : {commands::PREDICTION, commands::CONVERSION}) {
      SCOPED_TRACE(category);
      list.set_category(category);
      window_.UpdateLayout(list);
      const auto row = window_.GetFirstRowInClientCord();
      EXPECT_EQ(row.Top(), suggestion_row.Top());
      EXPECT_EQ(row.Height(), suggestion_row.Height());
      EXPECT_EQ(row.Width(), suggestion_row.Width());
      EXPECT_EQ(window_.GetCandidateColumnInClientCord().Left(),
                suggestion_text.Left());
      EXPECT_EQ(window_.GetLayoutSize().width, suggestion_size.width);
      EXPECT_EQ(window_.GetLayoutSize().height, suggestion_size.height);

      const auto selection = window_.GetSelectionRectInScreenCord();
      CPoint client_origin(0, 0);
      ASSERT_TRUE(window_.ClientToScreen(&client_origin));
      EXPECT_EQ(selection.Top() - client_origin.y, row.Bottom());
      EXPECT_EQ(selection.Height(), row.Height());
    }

    list.mutable_footer()->set_label("Ctrl+Delで履歴から削除");
    window_.UpdateLayout(list);
    EXPECT_EQ(window_.GetFirstRowInClientCord().Top(), suggestion_row.Top());
    EXPECT_GT(window_.GetLayoutSize().height, suggestion_size.height);
  }
}

TEST_F(CandidateWindowTest, CascadeKeepsItsExistingLayout) {
  window_.UseSumiAppearance();
  commands::CandidateWindow list;
  list.set_display_type(commands::CASCADE);
  list.set_category(commands::TRANSLITERATION);
  list.set_size(1);
  list.add_candidate()->set_value("あ");
  window_.UpdateLayout(list);
  EXPECT_EQ(window_.GetFirstRowInClientCord().Top(), 1);
}

TEST_F(CandidateWindowTest, SelectionUsesAQuietFillAndOneLeadingAccent) {
  RendererStyle dark;
  RendererStyleHandler::GetDefaultRendererStyle(&dark);
  RendererStyleHandler::ApplySumiCandidateWindowTheme(true, &dark);
  ASSERT_TRUE(RendererStyleHandler::SetRendererStyle(dark));
  window_.UseSumiAppearance();

  commands::CandidateWindow list;
  list.set_display_type(commands::MAIN);
  list.set_category(commands::CONVERSION);
  list.set_size(2);
  for (int i = 0; i < 2; ++i) {
    auto* candidate = list.add_candidate();
    candidate->set_index(i);
    candidate->set_value("あ");
    candidate->mutable_annotation()->set_shortcut(i == 0 ? "1" : "2");
  }

  constexpr COLORREF kCanvas = RGB(0x2b, 0x2b, 0x2b);
  constexpr COLORREF kSelected = RGB(0x38, 0x38, 0x38);
  constexpr COLORREF kAccent = RGB(0x44, 0xbf, 0xf3);
  const wil::unique_hdc dc(::CreateCompatibleDC(nullptr));
  ASSERT_TRUE(dc);
  for (const uint32_t dpi : {96u, 192u}) {
    SCOPED_TRACE(dpi);
    window_.UpdateDpi(dpi);
    list.set_focused_index(1);
    window_.UpdateLayout(list);
    const auto size = window_.GetLayoutSize();
    const auto first = window_.GetFirstRowInClientCord();
    const int y = first.Top() + first.Height() / 2;
    const int x = first.Left() + ::MulDiv(5, dpi, 96);
    uint32_t* pixels = nullptr;
    const wil::unique_hbitmap bitmap(
        CreateRendererLayeredWindowBitmap(dc.get(), size.width, size.height,
                                           &pixels));
    ASSERT_TRUE(bitmap);
    const auto selected = wil::SelectObject(dc.get(), bitmap.get());
    window_.OnPrintClient(dc.get(), PRF_CLIENT);
    EXPECT_EQ(::GetPixel(dc.get(), x, y), kCanvas);
    EXPECT_EQ(::GetPixel(dc.get(), x, y + first.Height()), kAccent);
    EXPECT_EQ(::GetPixel(dc.get(), size.width / 2, y + first.Height()),
              kSelected);

    list.set_focused_index(0);
    window_.UpdateLayout(list);
    window_.OnPrintClient(dc.get(), PRF_CLIENT);
    EXPECT_EQ(::GetPixel(dc.get(), x, y), kAccent);
    EXPECT_EQ(::GetPixel(dc.get(), x, y + first.Height()), kCanvas);
  }
}

TEST_F(CandidateWindowTest, MicaClipsTheWholePopupToItsDpiScaledOutline) {
  RendererStyle style;
  RendererStyleHandler::GetDefaultRendererStyle(&style);
  using Effect = RendererStyleHandler::CandidateWindowEffectStyle;
  const auto configure = [&](uint32_t radius, uint32_t opacity) {
    Effect effect;
    effect.opacity_percent = opacity;
    ASSERT_TRUE(RendererStyleHandler::SetRendererWindowStyles(
        style, style, {}, 6, radius, {}, effect));
  };
  configure(kSumiCandidateCornerRadiusDip, 100);
  window_.UseSumiAppearance();
  window_.UpdateDpi(192);
  commands::CandidateWindow list;
  list.set_display_type(commands::MAIN);
  list.set_category(commands::CONVERSION);
  list.set_size(1);
  auto* candidate = list.add_candidate();
  candidate->set_index(0);
  candidate->set_value("候補");
  window_.UpdateLayout(list);
  if (::GetWindowLongPtrW(window_.m_hWnd, GWL_EXSTYLE) & WS_EX_LAYERED) {
    GTEST_SKIP() << "Native Mica is unavailable on this desktop.";
  }

  const wil::unique_hrgn clip(::CreateRectRgn(0, 0, 0, 0));
  ASSERT_TRUE(clip);
  RECT work{};
  ASSERT_TRUE(GetWorkingAreaFromPoint(POINT{0, 0}, &work));
  const auto show_at_edge = [&](bool right) {
    const Size size = window_.GetLayoutSize();
    const Point position(right ? work.right - size.width - 8 : work.left + 8,
                         work.bottom - size.height - 8);
    ASSERT_TRUE(window_.ShowAt(position, HWND_BOTTOM));
  };
  const auto expect_outline = [&] {
    ASSERT_EQ(::GetWindowRgn(window_.m_hWnd, clip.get()), COMPLEXREGION);
    const Size size = window_.GetLayoutSize();
    EXPECT_FALSE(::PtInRegion(clip.get(), 0, 0));
    EXPECT_FALSE(::PtInRegion(clip.get(), size.width - 1, 0));
    EXPECT_FALSE(::PtInRegion(clip.get(), 0, size.height - 1));
    EXPECT_FALSE(::PtInRegion(clip.get(), size.width - 1, size.height - 1));
    EXPECT_TRUE(::PtInRegion(clip.get(), size.width / 2, 0));
    EXPECT_TRUE(::PtInRegion(clip.get(), 0, size.height / 2));
    EXPECT_TRUE(::PtInRegion(clip.get(), size.width / 2, size.height / 2));
  };

  show_at_edge(false);
  expect_outline();

  // A cached bitmap is not proof the HWND still has the associated region.
  ASSERT_NE(::SetWindowRgn(window_.m_hWnd, nullptr, FALSE), 0);
  show_at_edge(true);
  expect_outline();

  list.set_size(2);
  auto* next = list.add_candidate();
  next->set_index(1);
  next->set_value("別の候補を表示");
  window_.UpdateLayout(list);
  show_at_edge(true);
  expect_outline();

  configure(/*radius=*/0, /*opacity=*/100);
  window_.UpdateLayout(list);
  show_at_edge(false);
  EXPECT_EQ(::GetWindowRgn(window_.m_hWnd, clip.get()), ERROR);
  configure(kSumiCandidateCornerRadiusDip, 100);
  window_.UpdateLayout(list);
  show_at_edge(false);
  expect_outline();
  configure(kSumiCandidateCornerRadiusDip, /*opacity=*/90);
  window_.UpdateLayout(list);
  show_at_edge(true);
  EXPECT_TRUE(::GetWindowLongPtrW(window_.m_hWnd, GWL_EXSTYLE) & WS_EX_LAYERED);
  EXPECT_EQ(::GetWindowRgn(window_.m_hWnd, clip.get()), ERROR);
}

}  // namespace
}  // namespace mozc::renderer::win32
