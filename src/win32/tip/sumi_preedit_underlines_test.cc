// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/tip/sumi_preedit_underlines.h"

#include <optional>
#include <utility>
#include <vector>

#include "protocol/config.pb.h"
#include "testing/gunit.h"
#include "win32/tip/tip_display_attributes.h"

namespace mozc::win32::tsf {
namespace {

using Segment = commands::Preedit::Segment;
constexpr RECT kDocument{0, 0, 300, 100};
constexpr uint32_t BothScripts(SumiPreeditState state) {
  return SumiPreeditStyle{state, false}.bit() |
         SumiPreeditStyle{state, true}.bit();
}
constexpr uint32_t kInputFallback = BothScripts(SumiPreeditState::kInput);
constexpr uint32_t kZenzFallback = BothScripts(SumiPreeditState::kLiveCorrection);
constexpr uint32_t kNormalFallback = kInputFallback |
    BothScripts(SumiPreeditState::kUnfocused) |
    BothScripts(SumiPreeditState::kFocused);
const config::Config& Defaults() { return config::Config::default_instance(); }

TEST(SumiPreeditUnderlinesTest, AllUncommittedClausesGetAStroke) {
  commands::Output output;
  for (const auto annotation : {Segment::UNDERLINE, Segment::HIGHLIGHT,
                                 Segment::UNDERLINE}) {
    auto* segment = output.mutable_preedit()->add_segment();
    segment->set_value("未確定");
    segment->set_is_converted(output.preedit().segment_size() > 1);
    segment->set_annotation(annotation);
  }
  const auto layout = [](LONG start, LONG end) {
    return PreeditRangeBounds{{start * 20, 10, end * 20, 40}, false};
  };

  for (const bool live : {true, false}) {
    output.set_live_conversion(live);
    commands::RendererCommand command;
    AddSumiPreeditUnderlines(output, kNormalFallback, Defaults(), kDocument,
                            false, 30, layout, command);
    ASSERT_EQ(command.preedit_underlines_size(), 3);
    for (int i = 0; i < 3; ++i) {
      const auto& line = command.preedit_underlines(i);
      EXPECT_EQ(line.bounds().left(), i * 60);
      EXPECT_EQ(line.bounds().right(), (i + 1) * 60);
      EXPECT_EQ(line.converted(), i > 0);
      EXPECT_EQ(line.focused(), i == 1);
      EXPECT_TRUE(line.bold());
      EXPECT_FALSE(line.dotted());
    }
  }
}

TEST(SumiPreeditUnderlinesTest, MissingOptionalStyleDoesNotRedrawNativeClauses) {
  commands::Output output;
  output.set_live_conversion(true);
  auto* raw = output.mutable_preedit()->add_segment();
  raw->set_value("あい");
  raw->set_annotation(Segment::UNDERLINE);
  auto* converted = output.mutable_preedit()->add_segment();
  converted->set_value("日本語");
  converted->set_annotation(Segment::HIGHLIGHT);
  converted->set_is_converted(true);
  int layout_queries = 0;
  const auto layout = [&](LONG start, LONG end) {
    ++layout_queries;
    return PreeditRangeBounds{{start * 20, 10, end * 20, 40}, false};
  };

  commands::RendererCommand command;
  EXPECT_FALSE(HasSumiUnderlineFallback(output, kZenzFallback, Defaults()));
  AddSumiPreeditUnderlines(output, kZenzFallback, Defaults(), kDocument, false,
                          30, layout, command);
  EXPECT_EQ(layout_queries, 0);
  EXPECT_TRUE(command.preedit_underlines().empty());

  // If the optional style is actually used, draw only that clause and
  // preserve its offset after the preceding native clause.
  output.set_zenz_live_correction_applied(true);
  EXPECT_TRUE(HasSumiUnderlineFallback(output, kZenzFallback, Defaults()));
  AddSumiPreeditUnderlines(output, kZenzFallback, Defaults(), kDocument, false,
                          30, layout, command);
  ASSERT_EQ(command.preedit_underlines_size(), 1);
  EXPECT_TRUE(command.preedit_underlines(0).converted());
  EXPECT_TRUE(command.preedit_underlines(0).focused());
  EXPECT_EQ(command.preedit_underlines(0).bounds().left(), 40);
  EXPECT_EQ(command.preedit_underlines(0).bounds().right(), 100);
}

TEST(SumiPreeditUnderlinesTest, ExtendsFirstCharacterOnlyBoundsToTheLastGlyph) {
  commands::Output output;
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_value("漢字😀");
  segment->set_annotation(Segment::UNDERLINE);
  std::vector<std::pair<LONG, LONG>> requested;
  commands::RendererCommand command;
  AddSumiPreeditUnderlines(
      output, kInputFallback, Defaults(), kDocument, false, 30,
      [&](LONG start, LONG end) {
        requested.emplace_back(start, end);
        // Host returns only the first glyph in each requested range.
        return PreeditRangeBounds{{start * 20, 10, start * 20 + 20, 40},
                                  false};
      },
      command);
  ASSERT_EQ(command.preedit_underlines_size(), 1);
  EXPECT_EQ(command.preedit_underlines(0).bounds().right(), 60);
  EXPECT_EQ(requested,
            (std::vector<std::pair<LONG, LONG>>{{0, 4}, {2, 4}}));
}

TEST(SumiPreeditUnderlinesTest, SplitsWrappedRangesAndDoesNotInventBounds) {
  commands::Output output;
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_value("あいうえ");
  segment->set_annotation(Segment::UNDERLINE);
  const auto layout = [](LONG start, LONG end)
      -> std::optional<PreeditRangeBounds> {
    if (end <= 2) return PreeditRangeBounds{{start * 20, 10, end * 20, 40}, false};
    if (start >= 2) {
      return PreeditRangeBounds{{(start - 2) * 20, 40, (end - 2) * 20, 70}, false};
    }
    return PreeditRangeBounds{{0, 10, 40, 70}, false};
  };
  commands::RendererCommand command;
  AddSumiPreeditUnderlines(output, kInputFallback, Defaults(), kDocument, false,
                          30, layout, command);
  ASSERT_EQ(command.preedit_underlines_size(), 2);
  EXPECT_EQ(command.preedit_underlines(0).bounds().bottom(), 40);
  EXPECT_EQ(command.preedit_underlines(1).bounds().bottom(), 70);

  command.Clear();
  AddSumiPreeditUnderlines(
      output, kInputFallback, Defaults(), kDocument, false, 30,
      [](LONG, LONG) -> std::optional<PreeditRangeBounds> {
        return std::nullopt;
      },
      command);
  EXPECT_TRUE(command.preedit_underlines().empty());

  command.Clear();
  output.clear_preedit();  // Commit.
  AddSumiPreeditUnderlines(output, kInputFallback, Defaults(), kDocument, false,
                          30, layout, command);
  EXPECT_TRUE(command.preedit_underlines().empty());
}

TEST(SumiPreeditUnderlinesTest, MixedClauseUsesBothWeightsAndSharesVisibility) {
  commands::Output output;
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_value("食べるカナた");
  segment->set_annotation(Segment::HIGHLIGHT);
  segment->set_is_converted(true);
  constexpr auto kFocused = SumiPreeditState::kFocused;
  constexpr auto kOnlyHiragana = SumiPreeditStyle{kFocused, true}.bit();
  int queries = 0;
  const auto layout = [&](LONG begin, LONG end) {
    ++queries;
    return PreeditRangeBounds{{begin * 20, 10, end * 20, 40}, false};
  };
  config::Config config;
  const auto build = [&](uint32_t mask) {
    commands::RendererCommand command;
    AddSumiPreeditUnderlines(output, mask, config, kDocument, false, 30,
                            layout, command);
    return command;
  };

  const auto normal = build(BothScripts(kFocused));
  ASSERT_EQ(normal.preedit_underlines_size(), 4);
  for (int i = 0; i < 4; ++i) {
    const auto& line = normal.preedit_underlines(i);
    EXPECT_TRUE(line.focused());
    EXPECT_EQ(line.bold(), i % 2 == 0);
    EXPECT_FALSE(line.dotted());
  }
  EXPECT_EQ(normal.preedit_underlines(1).bounds().left(), 20);
  EXPECT_EQ(normal.preedit_underlines(1).bounds().right(), 60);
  EXPECT_EQ(normal.preedit_underlines(2).bounds().left(), 60);
  EXPECT_EQ(normal.preedit_underlines(2).bounds().right(), 100);

  config.set_sumi_bold_hiragana_underline(true);
  config.set_sumi_bold_converted_underline(false);
  const auto swapped = build(BothScripts(kFocused));
  ASSERT_EQ(swapped.preedit_underlines_size(), 4);
  EXPECT_FALSE(swapped.preedit_underlines(0).bold());
  EXPECT_TRUE(swapped.preedit_underlines(1).bold());
  EXPECT_EQ(build(kOnlyHiragana).preedit_underlines_size(), 2);

  config.set_sumi_show_unconverted_underline(false);
  EXPECT_EQ(build(BothScripts(kFocused)).preedit_underlines_size(), 2);
  EXPECT_FALSE(HasSumiUnderlineFallback(output, kOnlyHiragana, config));
  config.set_sumi_show_preedit_underlines(false);
  queries = 0;
  EXPECT_FALSE(HasSumiUnderlineFallback(output, BothScripts(kFocused), config));
  EXPECT_EQ(build(BothScripts(kFocused)).preedit_underlines_size(), 0);
  EXPECT_EQ(queries, 0);
}

TEST(SumiPreeditUnderlinesTest, DashedHiraganaAndManualEmphasisFollowTheTarget) {
  commands::Output output;
  auto* preedit = output.mutable_preedit();
  preedit->set_is_manual_conversion(true);
  for (const auto value : {"食べる", "本", "t"}) {
    auto* segment = preedit->add_segment();
    segment->set_value(value);
    segment->set_is_converted(true);
  }
  auto* first = preedit->mutable_segment(0);
  auto* second = preedit->mutable_segment(1);
  first->set_annotation(Segment::HIGHLIGHT);
  second->set_annotation(Segment::UNDERLINE);
  preedit->mutable_segment(2)->set_is_pending_roman(true);
  preedit->mutable_segment(2)->clear_is_converted();
  config::Config config;
  config.set_sumi_dashed_hiragana_underline(true);
  config.set_sumi_bold_hiragana_underline(true);
  config.set_sumi_bold_converted_underline(true);
  constexpr uint32_t kFallback =
      BothScripts(SumiPreeditState::kManualTarget) |
      BothScripts(SumiPreeditState::kManualUnfocused) |
      BothScripts(SumiPreeditState::kManualPendingRoman);
  const auto verify = [&](bool focus_first, bool emphasize) {
    commands::RendererCommand command;
    AddSumiPreeditUnderlines(
        output, kFallback, config, kDocument, false, 30,
        [](LONG begin, LONG end) {
          return PreeditRangeBounds{{begin * 20, 10, end * 20, 40}, false};
        }, command);
    ASSERT_EQ(command.preedit_underlines_size(), 4);
    for (int i = 0; i < 4; ++i) {
      const auto& line = command.preedit_underlines(i);
      const bool focused = i < 2 ? focus_first : i == 2 && !focus_first;
      EXPECT_EQ(line.converted(), i < 3);
      EXPECT_EQ(line.focused(), focused);
      EXPECT_EQ(line.dashed(), i == 1);
      EXPECT_EQ(line.dotted(), i == 3);
      EXPECT_EQ(line.bold(), focused && emphasize);
    }
  };
  verify(true, true);
  first->set_annotation(Segment::UNDERLINE);
  second->set_annotation(Segment::HIGHLIGHT);
  verify(false, true);
  config.set_sumi_emphasize_conversion_target(false);
  verify(false, false);
  config.set_sumi_show_preedit_underlines(false);
  EXPECT_FALSE(HasSumiUnderlineFallback(
      output, kFallback, config));
}

TEST(SumiPreeditUnderlinesTest, OnlyMeasuredOptInRunsUseTheOverlay) {
  commands::Output output;
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_value("漢かな字");
  segment->set_annotation(Segment::UNDERLINE);
  config::Config config;
  config.set_sumi_dashed_hiragana_underline(true);
  config.set_sumi_hiragana_underline_level(7);
  const auto layout = [](LONG start, LONG end) {
    return PreeditRangeBounds{{start * 20, 10, end * 20, 40}, false};
  };
  int budget = kSumiUnderlineGeometryBudget;
  EXPECT_TRUE(CanPlaceSumiUnderline(kDocument, false, 1, L"かな", layout, budget));
  EXPECT_FALSE(CanPlaceSumiUnderline(
      kDocument, false, 1, L"かな",
      [](LONG, LONG) { return PreeditRangeBounds{{20, 10, 21, 40}, false}; },
      budget));
  EXPECT_FALSE(CanPlaceSumiUnderline(
      RECT{0, 0, 30, 100}, false, 1, L"かな", layout, budget));

  commands::RendererCommand command;
  const std::pair<LONG, LONG> measured[] = {{1, 3}};
  AddSumiPreeditUnderlines(output, /*fallback_styles=*/0, config, kDocument,
                          false, 30, layout, command, measured);
  ASSERT_EQ(command.preedit_underlines_size(), 1);
  const auto& line = command.preedit_underlines(0);
  EXPECT_TRUE(line.dashed());
  EXPECT_EQ(line.level(), 7);
  EXPECT_EQ(line.bounds().left(), 20);
  EXPECT_EQ(line.bounds().right(), 60);
}

}  // namespace
}  // namespace mozc::win32::tsf
