#include "renderer/win32/text_renderer.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "testing/gunit.h"

#if defined(SUMI_IME_PREVIEW)
#include "config/sumi_font_catalog.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/renderer_style_handler.h"
#endif

namespace mozc {
namespace renderer {
namespace win32 {
namespace {

constexpr uint32_t kTestDpi = 96;

#if defined(SUMI_IME_PREVIEW)
TEST(TextRendererTest, PackagedFontWeightsAppearInCandidateText) {
  if (!::GetEnvironmentVariableW(L"SUMI_CHECK_PACKAGED_FONTS", nullptr, 0)) {
    GTEST_SKIP() << "Requires the MSI's fonts directory beside the test EXE.";
  }
  struct RestoreStyle {
    RendererStyle prior;
    ~RestoreStyle() { RendererStyleHandler::SetRendererStyle(prior); }
  } restore;
  ASSERT_TRUE(RendererStyleHandler::GetRendererStyle(&restore.prior));
  auto renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);
  constexpr int width = 340;
  constexpr int height = 64;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(info.bmiHeader);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  const auto paint = [&] {
    HDC dc = ::CreateCompatibleDC(nullptr);
    void* pixels = nullptr;
    HBITMAP bitmap = ::CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels,
                                        nullptr, 0);
    std::vector<uint8_t> result;
    if (dc != nullptr && bitmap != nullptr && pixels != nullptr) {
      const auto prior = ::SelectObject(dc, bitmap);
      constexpr size_t bytes = width * height * 4;
      std::memset(pixels, 0xff, bytes);
      renderer->RenderText(dc, L"候補 あ ア 日本語 Abc 123",
                           Rect(0, 0, width, height),
                           TextRenderer::FONTSET_CANDIDATE);
      ::GdiFlush();
      auto* first = static_cast<const uint8_t*>(pixels);
      result.assign(first, first + bytes);
      ::SelectObject(dc, prior);
    }
    ::DeleteObject(bitmap);
    ::DeleteDC(dc);
    return result;
  };
  for (int32_t id = config::kSumiLegacyModeFontCount;
       const auto* family = config::FindSumiFont(id); ++id) {
    std::set<std::vector<uint8_t>> seen;
    for (uint32_t weight = 300; weight <= 900; weight += 100) {
      if (!config::IsSumiTypefaceValid(id, weight)) {
        continue;
      }
      SCOPED_TRACE(::testing::Message() << family->name << ", " << weight);
      RendererStyle appearance;
      RendererStyleHandler::GetDefaultRendererStyle(&appearance);
      appearance.mutable_candidate_style()->set_font_name(family->name);
      appearance.mutable_candidate_style()->set_font_size(24);
      appearance.mutable_candidate_style()->set_font_weight(weight);
      ASSERT_TRUE(RendererStyleHandler::SetRendererStyle(appearance));
      renderer->OnThemeChanged();
      EXPECT_TRUE(renderer->SupportsVerticalText(TextRenderer::FONTSET_CANDIDATE));
      auto raster = paint();
      ASSERT_FALSE(raster.empty());
      EXPECT_TRUE(seen.insert(std::move(raster)).second);
    }
  }
}
#endif

TEST(TextRendererTest, ExistingHorizontalMeasurementRemainsAvailable) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);

  const Size size = renderer->MeasureString(
      TextRenderer::FONTSET_CANDIDATE, L"\u65E5\u672C\u8A9E");
  EXPECT_GT(size.width, 0);
  EXPECT_GT(size.height, 0);
}

TEST(TextRendererTest, VerticalMeasurementProducesSingleTopToBottomColumn) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);

  if (!renderer->SupportsVerticalText(TextRenderer::FONTSET_CANDIDATE)) {
    GTEST_SKIP() << "DirectWrite vertical text is unavailable.";
  }

  const Size one = renderer->MeasureStringVertical(
      TextRenderer::FONTSET_CANDIDATE, L"\u65E5");
  const Size three = renderer->MeasureStringVertical(
      TextRenderer::FONTSET_CANDIDATE, L"\u65E5\u672C\u8A9E");

  EXPECT_GT(one.width, 0);
  EXPECT_GT(one.height, 0);
  EXPECT_GT(three.width, 0);
  EXPECT_GT(three.height, one.height);
  EXPECT_GE(three.height, three.width);
}

TEST(TextRendererTest, VerticalMeasurementHandlesPunctuationLatinAndDigits) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);

  if (!renderer->SupportsVerticalText(TextRenderer::FONTSET_CANDIDATE)) {
    GTEST_SKIP() << "DirectWrite vertical text is unavailable.";
  }

  const Size size = renderer->MeasureStringVertical(
      TextRenderer::FONTSET_CANDIDATE,
      L"\u300C\u65E5\u672C\u8A9E\u300D\u3001ABC2026\u3002");

  EXPECT_GT(size.width, 0);
  EXPECT_GT(size.height, 0);
  EXPECT_GT(size.height, size.width);
}

TEST(TextRendererTest, VerticalRubyMeasurementProducesSingleColumn) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);

  if (!renderer->SupportsVerticalText(TextRenderer::FONTSET_RUBY)) {
    GTEST_SKIP() << "DirectWrite vertical ruby text is unavailable.";
  }

  const Size size = renderer->MeasureStringVertical(
      TextRenderer::FONTSET_RUBY, L"\u3042\u3044\u3059\u308b");

  EXPECT_GT(size.width, 0);
  EXPECT_GT(size.height, 0);
  EXPECT_GT(size.height, size.width);
}

// Render the same long vertical prefix with two distinct final glyphs.
// Only the newest (leftmost) columns should remain inside the viewport.
TEST(TextRendererTest, VerticalWrappedViewportDisplaysLatestCharacter) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);
  ASSERT_TRUE(renderer->SupportsVerticalWrappedText(
      TextRenderer::FONTSET_RUBY))
      << "This regression requires native DirectWrite vertical wrapping.";

  constexpr int kBitmapWidth = 120;
  constexpr int kBitmapHeight = 100;
  constexpr int kColumnHeight = 70;
  constexpr int kVisibleWidth = 64;
  const std::wstring common(160, L'\u65E5');
  const std::wstring reading_a = common + L'\u6728';  // 木
  const std::wstring reading_b = common + L'\u76EE';  // 目
  const Size a_layout = renderer->MeasureStringVerticalWrapped(
      TextRenderer::FONTSET_RUBY, reading_a, kColumnHeight);
  const Size b_layout = renderer->MeasureStringVerticalWrapped(
      TextRenderer::FONTSET_RUBY, reading_b, kColumnHeight);
  ASSERT_GT(a_layout.width, kVisibleWidth);
  ASSERT_GT(b_layout.width, kVisibleWidth);
  ASSERT_EQ(a_layout.width, b_layout.width)
      << "Same-length full-width suffix glyphs should have equal layout width.";

  const auto render = [&](const std::wstring &text, int full_width) {
    std::vector<uint8_t> output;
    HDC dc = ::CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
      return output;
    }
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = kBitmapWidth;
    info.bmiHeader.biHeight = -kBitmapHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = ::CreateDIBSection(
        dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap != nullptr && bits != nullptr) {
      HGDIOBJ previous = ::SelectObject(dc, bitmap);
      if (previous != nullptr && previous != HGDI_ERROR) {
        std::memset(bits, 0xff, kBitmapWidth * kBitmapHeight * 4);
        renderer->RenderTextVerticalWrappedViewport(
            dc, text, Rect(8, 8, kVisibleWidth, kColumnHeight),
            full_width, TextRenderer::FONTSET_RUBY);
        ::GdiFlush();
        const auto *bytes = static_cast<const uint8_t *>(bits);
        output.assign(bytes, bytes + kBitmapWidth * kBitmapHeight * 4);
        ::SelectObject(dc, previous);
      }
      ::DeleteObject(bitmap);
    }
    ::DeleteDC(dc);
    return output;
  };

  const std::vector<uint8_t> image_a = render(reading_a, a_layout.width);
  const std::vector<uint8_t> image_b = render(reading_b, b_layout.width);
  ASSERT_FALSE(image_a.empty());
  ASSERT_FALSE(image_b.empty());
  EXPECT_TRUE(image_a != image_b)
      << "Different final characters must alter visible vertical pixels.";
}

TEST(TextRendererTest, VerticalWrappedMeasurementFlowsIntoLeftColumns) {
  std::unique_ptr<TextRenderer> renderer = TextRenderer::Create(kTestDpi);
  ASSERT_NE(renderer, nullptr);

  if (!renderer->SupportsVerticalWrappedText(
          TextRenderer::FONTSET_INFOLIST_DESCRIPTION)) {
    GTEST_SKIP() << "DirectWrite wrapped vertical text is unavailable.";
  }

  const Size one = renderer->MeasureStringVertical(
      TextRenderer::FONTSET_INFOLIST_DESCRIPTION, L"\u65E5");
  ASSERT_GT(one.width, 0);
  ASSERT_GT(one.height, 0);

  const int constrained_height = one.height * 4;
  const Size wrapped = renderer->MeasureStringVerticalWrapped(
      TextRenderer::FONTSET_INFOLIST_DESCRIPTION,
      L"\u65E5\u672C\u8A9E\u306E\u7528\u4F8B\u3092"
      L"\u7E26\u66F8\u304D\u3067\u8868\u793A\u3059\u308B\u3002",
      constrained_height);

  EXPECT_GT(wrapped.width, one.width);
  EXPECT_GT(wrapped.height, 0);
  EXPECT_LE(wrapped.height, constrained_height);
}

}  // namespace
}  // namespace win32
}  // namespace renderer
}  // namespace mozc
