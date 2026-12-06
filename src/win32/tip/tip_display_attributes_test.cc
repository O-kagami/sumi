// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "win32/tip/tip_display_attributes.h"

#include <guiddef.h>
#include <msctf.h>
#include <wil/resource.h>

#include <array>
#include <string_view>
#include <utility>
#include <vector>

#include "config/config_handler.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace win32 {
namespace tsf {

namespace {

class TestableTipDisplayAttribute : public TipDisplayAttribute {
 public:
  TestableTipDisplayAttribute(const GUID& guid,
                              const TF_DISPLAYATTRIBUTE& attribute,
                              const std::wstring_view description)
      : TipDisplayAttribute(guid, attribute, description) {}
};

constexpr TF_DISPLAYATTRIBUTE kTestAttribute = {
    {TF_CT_NONE, {}},  // text color
    {TF_CT_NONE, {}},  // background color
    TF_LS_DOT,         // underline style
    FALSE,             // underline boldness
    {TF_CT_NONE, {}},  // underline color
    TF_ATTR_INPUT      // attribute info
};

constexpr TF_DISPLAYATTRIBUTE kTestUserAttribute = {
    {TF_CT_NONE, {}},         // text color
    {TF_CT_NONE, {}},         // background color
    TF_LS_SOLID,              // underline style
    TRUE,                     // underline boldness
    {TF_CT_NONE, {}},         // underline color
    TF_ATTR_TARGET_CONVERTED  // attribute info
};

// {4D20DBEC-C60E-4DAC-B456-9222521E5036}
constexpr GUID kTestGuid = {0x4d20dbec,
                            0xc60e,
                            0x4dac,
                            {0xb4, 0x56, 0x92, 0x22, 0x52, 0x1e, 0x50, 0x36}};

constexpr std::wstring_view kTestDescription = L"This is test description!";

MATCHER_P(IsSameColor, color, "") {
  return arg.cr == color.cr && arg.nIndex == color.nIndex &&
         arg.type == color.type;
}

class TipDisplayAttributesConfigTest : public testing::TestWithTempUserProfile {
 protected:
  // The profile is new, but the process may hold the previous test's snapshot.
  void SetUp() override { config::ConfigHandler::Reload(); }
};

#if defined(SUMI_IME_PREVIEW)
auto MakeAttribute(SumiPreeditState state, bool hiragana) {
  return MakeSumiDisplayAttribute(SumiPreeditStyle{state, hiragana}.index());
}

void ExpectSumiUnderlineColor(const TF_DA_COLOR& color) {
  if (color.type == TF_CT_SYSCOLOR) {
    EXPECT_EQ(color.nIndex, COLOR_WINDOWTEXT);
  } else {
    EXPECT_EQ(color.type, TF_CT_COLORREF);
    EXPECT_EQ(color.cr, RGB(0x28, 0x78, 0xd4));
  }
}
#endif

auto MakePendingRomanAttribute() {
#if defined(SUMI_IME_PREVIEW)
  return MakeAttribute(SumiPreeditState::kPendingRoman, /*hiragana=*/false);
#else
  return MakeComPtr<TipDisplayAttributePendingRoman>();
#endif
}

void ExpectInputUnderline(const TF_DISPLAYATTRIBUTE& info) {
  EXPECT_EQ(info.lsStyle, TF_LS_DOT);
#if defined(SUMI_IME_PREVIEW)
  // Pending Latin letters use the non-hiragana weight but keep a dotted line.
  EXPECT_TRUE(info.fBoldLine);
  ExpectSumiUnderlineColor(info.crLine);
#else
  EXPECT_FALSE(info.fBoldLine);
  EXPECT_EQ(info.crLine.type, TF_CT_SYSCOLOR);
  EXPECT_EQ(info.crLine.nIndex, COLOR_GRAYTEXT);
#endif
}

#if defined(SUMI_IME_PREVIEW)
TEST(TipDisplayAttributesTest, LiveConversionKeepsRawTextDistinct) {
  using Segment = commands::Preedit::Segment;
  commands::Output output;
  output.set_live_conversion(true);
  output.set_live_conversion_pending(true);
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_annotation(Segment::UNDERLINE);
  EXPECT_EQ(GetSumiPreeditState(output, *segment), SumiPreeditState::kInput);

  // The same annotation can also be used for an already-converted prefix
  // retained while new input is waiting for the live conversion timer.
  segment->set_is_converted(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment), SumiPreeditState::kUnfocused);

  segment->set_annotation(Segment::HIGHLIGHT);
  segment->set_is_pending_roman(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kPendingRoman);
}

TEST(TipDisplayAttributesTest, ManualConversionHasADistinctFocusStyle) {
  commands::Output output;
  auto* segment = output.mutable_preedit()->add_segment();
  segment->set_is_converted(true);
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  output.set_live_conversion(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment), SumiPreeditState::kFocused);

  output.set_zenz_live_correction_applied(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kLiveCorrection);

  output.clear_zenz_live_correction_applied();
  output.set_live_conversion(false);
  EXPECT_EQ(GetSumiPreeditState(output, *segment), SumiPreeditState::kFocused);
  output.mutable_preedit()->set_is_manual_conversion(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kManualTarget);
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kManualUnfocused);
  segment->set_is_converted(false);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kManualInput);
  segment->set_is_pending_roman(true);
  EXPECT_EQ(GetSumiPreeditState(output, *segment),
            SumiPreeditState::kManualPendingRoman);
}

TEST_F(TipDisplayAttributesConfigTest,
       ConvertedClausesUseBoldBlueUnderlinesInsteadOfWhite) {
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_use_custom_preedit_target_underline_color(true);
  config.set_preedit_target_underline_color(0xffffff);
  config.set_use_custom_zenz_live_correction_underline_color(true);
  config.set_zenz_live_correction_underline_color(0xffffff);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
  const auto input = MakeAttribute(SumiPreeditState::kInput, true);
  const auto focused = MakeAttribute(SumiPreeditState::kFocused, false);
  const auto converted = MakeAttribute(SumiPreeditState::kUnfocused, false);
  const auto corrected = MakeAttribute(SumiPreeditState::kLiveCorrection, false);
  TF_DISPLAYATTRIBUTE info{};
  ASSERT_EQ(input->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);
  EXPECT_FALSE(info.fBoldLine);
  ExpectSumiUnderlineColor(info.crLine);
  ASSERT_EQ(converted->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);
  EXPECT_EQ(info.bAttr, TF_ATTR_CONVERTED);
  EXPECT_TRUE(info.fBoldLine);
  ExpectSumiUnderlineColor(info.crLine);
  ASSERT_EQ(corrected->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);
  EXPECT_EQ(info.bAttr, TF_ATTR_TARGET_CONVERTED);
  EXPECT_TRUE(info.fBoldLine);
  ExpectSumiUnderlineColor(info.crLine);
  ASSERT_EQ(focused->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);
  EXPECT_EQ(info.bAttr, TF_ATTR_TARGET_CONVERTED);
  EXPECT_TRUE(info.fBoldLine);
  ExpectSumiUnderlineColor(info.crLine);
}

TEST(TipDisplayAttributesTest, SumiPreeditDoesNotUseMozkeyAttributeId) {
  constexpr GUID kMozkeyInput = {
      0x84ca1e7e, 0x3020, 0x4d1c,
      {0x89, 0x68, 0xdd, 0xa3, 0x72, 0xd1, 0xe0, 0x67}};
  for (size_t i = 0; i < kSumiDisplayAttributeCount; ++i) {
    EXPECT_FALSE(::IsEqualGUID(GetSumiDisplayAttributeGuid(i), kMozkeyInput));
  }
}

TEST_F(TipDisplayAttributesConfigTest, WeightDependsOnScriptNotClauseState) {
  const std::array states{SumiPreeditState::kInput, SumiPreeditState::kFocused,
                          SumiPreeditState::kUnfocused,
                          SumiPreeditState::kLiveCorrection};
  const auto verify = [&](bool bold_hiragana) {
    for (const auto state : states) {
      for (const bool hiragana : {true, false}) {
        const auto attribute = MakeAttribute(state, hiragana);
        TF_DISPLAYATTRIBUTE info{};
        ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
        EXPECT_EQ(info.lsStyle, TF_LS_SOLID);
        EXPECT_EQ(info.fBoldLine != FALSE,
                  hiragana ? bold_hiragana : !bold_hiragana);
        const auto expected_state =
            state == SumiPreeditState::kInput       ? TF_ATTR_INPUT
            : state == SumiPreeditState::kUnfocused ? TF_ATTR_CONVERTED
                                                    : TF_ATTR_TARGET_CONVERTED;
        EXPECT_EQ(info.bAttr, expected_state);
      }
    }
  };
  verify(false);
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_sumi_bold_hiragana_underline(true);
  config.set_sumi_bold_converted_underline(false);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
  verify(true);
}

TEST_F(TipDisplayAttributesConfigTest, HiraganaCanBeHiddenInConvertedClauses) {
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_sumi_show_unconverted_underline(false);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
  for (const bool hiragana : {true, false}) {
    const auto attribute = MakeAttribute(SumiPreeditState::kFocused, hiragana);
    TF_DISPLAYATTRIBUTE info{};
    ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
    EXPECT_EQ(info.lsStyle, hiragana ? TF_LS_NONE : TF_LS_SOLID);
    EXPECT_EQ(info.fBoldLine != FALSE, !hiragana);
    EXPECT_EQ(info.bAttr, TF_ATTR_TARGET_CONVERTED);
  }
}

TEST_F(TipDisplayAttributesConfigTest, OnlyTheManualTargetCanBeBoldAndBlue) {
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_sumi_dashed_hiragana_underline(true);
  config.set_sumi_bold_hiragana_underline(true);
  config.set_sumi_bold_converted_underline(true);

  using enum SumiPreeditState;
  const struct {
    SumiPreeditState state;
    TF_DA_ATTR_INFO attribute;
  } cases[] = {
      {kManualTarget, TF_ATTR_TARGET_CONVERTED},
      {kManualUnfocused, TF_ATTR_CONVERTED},
      {kManualInput, TF_ATTR_INPUT},
      {kManualPendingRoman, TF_ATTR_INPUT},
  };
  for (const bool emphasize : {true, false}) {
    config.set_sumi_emphasize_conversion_target(emphasize);
    ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
    for (const auto& c : cases) {
      for (const bool hiragana : {false, true}) {
        auto attribute = MakeAttribute(c.state, hiragana);
        TF_DISPLAYATTRIBUTE info{};
        ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
        EXPECT_EQ(info.lsStyle, c.state == kManualPendingRoman ? TF_LS_DOT
                                : hiragana                    ? TF_LS_DASH
                                                              : TF_LS_SOLID);
        EXPECT_EQ(info.fBoldLine != FALSE, emphasize && c.state == kManualTarget);
        EXPECT_EQ(info.bAttr, c.attribute);
        ExpectSumiUnderlineColor(info.crLine);
      }
    }
  }

  config.set_sumi_bold_hiragana_underline(false);
  config.set_sumi_bold_converted_underline(false);
  config.set_sumi_emphasize_conversion_target(true);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
  TF_DISPLAYATTRIBUTE info{};
  ASSERT_EQ(MakeAttribute(kManualTarget, true)->GetAttributeInfo(&info), S_OK);
  EXPECT_TRUE(info.fBoldLine);
  EXPECT_EQ(info.lsStyle, TF_LS_DASH);
}

TEST_F(TipDisplayAttributesConfigTest, OverlayKeepsTheTsfRoleWithoutNativeInk) {
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_sumi_show_preedit_underlines(true);
  config.set_sumi_show_unconverted_underline(true);
  config.set_sumi_dashed_hiragana_underline(true);
  config.set_sumi_hiragana_underline_level(4);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));

  using enum SumiPreeditState;
  EXPECT_EQ(GetSumiUnderline({kInput, true}, config).level, 4);
  EXPECT_TRUE(WantsSumiUnderlineOverlay({kInput, true}, config));
  EXPECT_FALSE(WantsSumiUnderlineOverlay({kInput, false}, config));
  TF_DISPLAYATTRIBUTE info{};
  ASSERT_EQ(MakeAttribute(kInput, true)->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.lsStyle, TF_LS_DASH);
  EXPECT_FALSE(info.fBoldLine);
  for (const auto [state, role] : {
           std::pair{kManualTarget, TF_ATTR_TARGET_CONVERTED},
           std::pair{kManualUnfocused, TF_ATTR_CONVERTED},
           std::pair{kManualInput, TF_ATTR_INPUT},
           std::pair{kManualPendingRoman, TF_ATTR_INPUT}}) {
    auto attribute = MakeSumiDisplayAttribute(SumiOverlayAttributeIndex(state));
    ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
    EXPECT_EQ(info.bAttr, role);
    EXPECT_EQ(info.lsStyle, TF_LS_NONE);
    EXPECT_FALSE(info.fBoldLine);
    EXPECT_EQ(info.crLine.type, TF_CT_NONE);
  }
  config.set_sumi_show_unconverted_underline(false);
  EXPECT_FALSE(WantsSumiUnderlineOverlay({kInput, true}, config));
}

TEST_F(TipDisplayAttributesConfigTest, MasterSwitchSuppressesEveryUnderline) {
  auto config = config::ConfigHandler::GetCopiedConfig();
  config.set_sumi_show_preedit_underlines(false);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config));

  for (size_t i = 0; i < kSumiDisplayAttributeCount; ++i) {
    const auto attribute = MakeSumiDisplayAttribute(i);
    TF_DISPLAYATTRIBUTE info{};
    ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
    EXPECT_EQ(info.lsStyle, TF_LS_NONE);
    EXPECT_EQ(info.crLine.type, TF_CT_NONE);
    EXPECT_FALSE(info.fBoldLine);
  }
}

TEST(TipDisplayAttributesTest, MixedScriptRunsKeepUtf16Boundaries) {
  // Decomposed が, a long vowel mark, supplementary kanji + IVS, hiragana,
  // halfwidth katakana + dakuten, then supplementary hiragana.
  constexpr std::wstring_view text =
      L"食べか\u3099ー\U00020BB7\U000E0100た\uFF76\uFF9E\U0001B001";
  constexpr auto state = SumiPreeditState::kFocused;
  struct Run {
    size_t begin, end;
    SumiPreeditStyle style;
    bool operator==(const Run&) const = default;
  };
  std::vector<Run> actual;
  VisitSumiPreeditRuns(state, text,
                      [&](size_t begin, size_t end, SumiPreeditStyle style) {
                        actual.push_back({begin, end, style});
                        return true;
                      });
  EXPECT_EQ(actual, (std::vector<Run>{{0, 1, {state, false}},
                                     {1, 5, {state, true}},
                                     {5, 9, {state, false}},
                                     {9, 10, {state, true}},
                                     {10, 12, {state, false}},
                                     {12, 14, {state, true}}}));
}
#endif

TEST(TipDisplayAttributesTest, BasicTest) {
  TestableTipDisplayAttribute attribute(kTestGuid, kTestAttribute,
                                        kTestDescription);

  wil::unique_bstr desc;
  EXPECT_EQ(attribute.GetDescription(desc.put()), S_OK);
  EXPECT_EQ(desc.get(), kTestDescription);

  GUID guid;
  EXPECT_EQ(attribute.GetGUID(&guid), S_OK);
  EXPECT_NE(::IsEqualGUID(kTestGuid, guid), FALSE);

  TF_DISPLAYATTRIBUTE info;
  EXPECT_EQ(attribute.GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.bAttr, kTestAttribute.bAttr);
  EXPECT_THAT(info.crBk, IsSameColor(kTestAttribute.crBk));
  EXPECT_THAT(info.crLine, IsSameColor(kTestAttribute.crLine));
  EXPECT_THAT(info.crText, IsSameColor(kTestAttribute.crText));
  EXPECT_EQ(info.fBoldLine, kTestAttribute.fBoldLine);
  EXPECT_EQ(info.lsStyle, kTestAttribute.lsStyle);
}

TEST_F(TipDisplayAttributesConfigTest,
       PendingRomanHasInputUnderlineWithoutTextColorsByDefault) {
  const auto attribute = MakePendingRomanAttribute();

  TF_DISPLAYATTRIBUTE info;
  ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_NONE);
  EXPECT_EQ(info.crBk.type, TF_CT_NONE);
  ExpectInputUnderline(info);
  EXPECT_EQ(info.bAttr, TF_ATTR_INPUT);
}

TEST_F(TipDisplayAttributesConfigTest,
       ZenzLiveCorrectionUsesCustomColorsAndPerChannelTargetFallback) {
  ClearGeckoDisplayCompatibilityBackground();

  config::Config config = config::ConfigHandler::GetCopiedConfig();

  config.set_use_custom_preedit_target_text_color(true);
  config.set_preedit_target_text_color(0x010203);
  config.set_use_custom_preedit_target_background_color(true);
  config.set_preedit_target_background_color(0x040506);
  config.set_use_custom_preedit_target_underline_color(true);
  config.set_preedit_target_underline_color(0x070809);

  config.set_use_custom_zenz_live_correction_text_color(true);
  config.set_zenz_live_correction_text_color(0x112233);
  config.set_use_custom_zenz_live_correction_background_color(false);
  config.set_use_custom_zenz_live_correction_underline_color(false);

  config::ConfigHandler::SetConfig(config);

#if defined(SUMI_IME_PREVIEW)
  const auto attribute = MakeAttribute(SumiPreeditState::kLiveCorrection, false);
#else
  const auto attribute = MakeComPtr<TipDisplayAttributeZenzLiveCorrection>();
#endif
  TF_DISPLAYATTRIBUTE info = {};
  ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_TRUE(info.fBoldLine);
  EXPECT_EQ(info.bAttr, TF_ATTR_TARGET_CONVERTED);

  EXPECT_EQ(info.crText.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crText.cr, RGB(0x11, 0x22, 0x33));
  EXPECT_EQ(info.crBk.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crBk.cr, RGB(0x04, 0x05, 0x06));
#if defined(SUMI_IME_PREVIEW)
  ExpectSumiUnderlineColor(info.crLine);
#else
  EXPECT_EQ(info.crLine.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crLine.cr, RGB(0x07, 0x08, 0x09));
#endif
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);

  config.set_use_custom_zenz_live_correction_background_color(true);
  config.set_zenz_live_correction_background_color(0x445566);
  config.set_use_custom_zenz_live_correction_underline_color(true);
  config.set_zenz_live_correction_underline_color(0x778899);
  config::ConfigHandler::SetConfig(config);

  ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crText.cr, RGB(0x11, 0x22, 0x33));
  EXPECT_EQ(info.crBk.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crBk.cr, RGB(0x44, 0x55, 0x66));
#if defined(SUMI_IME_PREVIEW)
  ExpectSumiUnderlineColor(info.crLine);
#else
  EXPECT_EQ(info.crLine.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crLine.cr, RGB(0x77, 0x88, 0x99));
#endif

  config.set_use_custom_preedit_target_text_color(false);
  config.set_use_custom_preedit_target_background_color(false);
  config.set_use_custom_preedit_target_underline_color(false);
  config.set_use_custom_zenz_live_correction_text_color(false);
  config.set_use_custom_zenz_live_correction_background_color(false);
  config.set_use_custom_zenz_live_correction_underline_color(false);
  config::ConfigHandler::SetConfig(config);

  ASSERT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_NONE);
  EXPECT_EQ(info.crBk.type, TF_CT_NONE);
#if defined(SUMI_IME_PREVIEW)
  ExpectSumiUnderlineColor(info.crLine);
#else
  EXPECT_EQ(info.crLine.type, TF_CT_NONE);
#endif
  EXPECT_EQ(info.lsStyle, TF_LS_SOLID);

  ClearGeckoDisplayCompatibilityBackground();
}

TEST(TipDisplayAttributesTest, SetAttributeInfo) {
  TestableTipDisplayAttribute attribute(kTestGuid, kTestAttribute,
                                        kTestDescription);

  EXPECT_EQ(attribute.SetAttributeInfo(&kTestUserAttribute), S_OK);

  TF_DISPLAYATTRIBUTE info;
  EXPECT_EQ(attribute.GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.bAttr, kTestUserAttribute.bAttr);
  EXPECT_THAT(info.crBk, IsSameColor(kTestUserAttribute.crBk));
  EXPECT_THAT(info.crLine, IsSameColor(kTestUserAttribute.crLine));
  EXPECT_THAT(info.crText, IsSameColor(kTestUserAttribute.crText));
  EXPECT_EQ(info.fBoldLine, kTestUserAttribute.fBoldLine);
  EXPECT_EQ(info.lsStyle, kTestUserAttribute.lsStyle);

  EXPECT_EQ(attribute.Reset(), S_OK);
  EXPECT_EQ(attribute.GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.bAttr, kTestAttribute.bAttr);
  EXPECT_THAT(info.crBk, IsSameColor(kTestAttribute.crBk));
  EXPECT_THAT(info.crLine, IsSameColor(kTestAttribute.crLine));
  EXPECT_THAT(info.crText, IsSameColor(kTestAttribute.crText));
  EXPECT_EQ(info.fBoldLine, kTestAttribute.fBoldLine);
  EXPECT_EQ(info.lsStyle, kTestAttribute.lsStyle);
}


TEST_F(TipDisplayAttributesConfigTest, PendingRomanUsesSystemGrayTextWhenRequested) {
  SetPendingRomanDisplayAttributeSystemGray();

  const auto attribute = MakePendingRomanAttribute();
  TF_DISPLAYATTRIBUTE info = {};
  EXPECT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_SYSCOLOR);
  EXPECT_EQ(info.crText.nIndex, COLOR_GRAYTEXT);
  EXPECT_EQ(info.crBk.type, TF_CT_NONE);
  ExpectInputUnderline(info);
  EXPECT_EQ(info.bAttr, TF_ATTR_INPUT);

  SetPendingRomanDisplayAttributeCompatibilityFallback();
}

TEST_F(TipDisplayAttributesConfigTest, PendingRomanUsesSampledColorsWhenRequested) {
  constexpr COLORREF kText = RGB(0x91, 0x92, 0x93);
  constexpr COLORREF kBackground = RGB(0x21, 0x22, 0x23);
  SetPendingRomanDisplayAttributeSampledColors(
      kText, kBackground, true);

  const auto attribute = MakePendingRomanAttribute();
  TF_DISPLAYATTRIBUTE info = {};
  EXPECT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crText.cr, kText);
  EXPECT_EQ(info.crBk.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crBk.cr, kBackground);
  ExpectInputUnderline(info);
  EXPECT_EQ(info.bAttr, TF_ATTR_INPUT);

  SetPendingRomanDisplayAttributeCompatibilityFallback();
}


TEST_F(TipDisplayAttributesConfigTest,
       PendingRomanSampledColorCanPreserveForegroundOnlyBehavior) {
  constexpr COLORREF kText = RGB(0x91, 0x92, 0x93);
  constexpr COLORREF kBackground = RGB(0x21, 0x22, 0x23);
  SetPendingRomanDisplayAttributeSampledColors(
      kText, kBackground, false);

  const auto attribute = MakePendingRomanAttribute();
  TF_DISPLAYATTRIBUTE info = {};
  EXPECT_EQ(attribute->GetAttributeInfo(&info), S_OK);
  EXPECT_EQ(info.crText.type, TF_CT_COLORREF);
  EXPECT_EQ(info.crText.cr, kText);
  EXPECT_EQ(info.crBk.type, TF_CT_NONE);
  ExpectInputUnderline(info);

  SetPendingRomanDisplayAttributeCompatibilityFallback();
}

TEST(TipDisplayAttributesTest,
     GeckoCompatibilityBackgroundIsAddedOnlyWhenRequested) {
  constexpr COLORREF kText = RGB(0x11, 0x22, 0x33);
  constexpr COLORREF kBackground = RGB(0x44, 0x55, 0x66);

  TF_DISPLAYATTRIBUTE foreground_only = {};
  foreground_only.crText.type = TF_CT_COLORREF;
  foreground_only.crText.cr = kText;
  foreground_only.crBk.type = TF_CT_NONE;

  SetGeckoDisplayCompatibilityBackground(kBackground, false);
  ApplyGeckoDisplayCompatibilityBackground(&foreground_only);
  EXPECT_EQ(foreground_only.crBk.type, TF_CT_NONE);

  SetGeckoDisplayCompatibilityBackground(kBackground, true);
  ApplyGeckoDisplayCompatibilityBackground(&foreground_only);
  EXPECT_EQ(foreground_only.crBk.type, TF_CT_COLORREF);
  EXPECT_EQ(foreground_only.crBk.cr, kBackground);

  TF_DISPLAYATTRIBUTE already_has_background = {};
  already_has_background.crText.type = TF_CT_COLORREF;
  already_has_background.crText.cr = kText;
  already_has_background.crBk.type = TF_CT_COLORREF;
  already_has_background.crBk.cr = RGB(0xaa, 0xbb, 0xcc);
  ApplyGeckoDisplayCompatibilityBackground(&already_has_background);
  EXPECT_EQ(already_has_background.crBk.cr, RGB(0xaa, 0xbb, 0xcc));

  TF_DISPLAYATTRIBUTE no_foreground = {};
  no_foreground.crText.type = TF_CT_NONE;
  no_foreground.crBk.type = TF_CT_NONE;
  ApplyGeckoDisplayCompatibilityBackground(&no_foreground);
  EXPECT_EQ(no_foreground.crBk.type, TF_CT_NONE);

  ClearGeckoDisplayCompatibilityBackground();
}

}  // namespace
}  // namespace tsf
}  // namespace win32
}  // namespace mozc
