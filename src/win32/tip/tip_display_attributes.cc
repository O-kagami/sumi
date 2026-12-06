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

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "base/util.h"
#include "base/win32/com.h"
#include "base/win32/wide_char.h"
#include "config/config_handler.h"
#include "config/sumi_underline_level.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"

namespace mozc {
namespace win32 {
namespace tsf {

namespace {

constexpr std::wstring_view kInputDescription =
    L"TextService Display Attribute Input";
constexpr TF_DISPLAYATTRIBUTE kInputAttribute = {
    {TF_CT_NONE, {}},  // text color
    {TF_CT_NONE, {}},  // background color
    TF_LS_DOT,         // underline style
    FALSE,             // underline boldness
    {TF_CT_NONE, {}},  // underline color
    TF_ATTR_INPUT      // attribute info
};

constexpr std::wstring_view kConvertedDescription =
    L"TextService Display Attribute Converted";
constexpr TF_DISPLAYATTRIBUTE kConvertedAttribute = {
    {TF_CT_NONE, {}},         // text color
    {TF_CT_NONE, {}},         // background color
    TF_LS_SOLID,              // underline style
    TRUE,                     // underline boldness
    {TF_CT_NONE, {}},         // underline color
    TF_ATTR_TARGET_CONVERTED  // attribute info
};

constexpr std::wstring_view kZenzLiveCorrectionDescription =
    L"TextService Display Attribute Zenz Live Correction";
constexpr std::wstring_view kPendingRomanDescription =
    L"TextService Display Attribute Pending Roman";

COLORREF RgbHexToColorRef(const uint32_t rgb) {
  const BYTE r = static_cast<BYTE>((rgb >> 16) & 0xff);
  const BYTE g = static_cast<BYTE>((rgb >> 8) & 0xff);
  const BYTE b = static_cast<BYTE>(rgb & 0xff);
  return RGB(r, g, b);
}

TF_DA_COLOR NoColor() {
  TF_DA_COLOR color = {};
  color.type = TF_CT_NONE;
  return color;
}

TF_DA_COLOR CustomColor(const uint32_t rgb) {
  TF_DA_COLOR color = {};
  color.type = TF_CT_COLORREF;
  color.cr = RgbHexToColorRef(rgb);
  return color;
}

TF_DA_COLOR SystemColor(const int index) {
  TF_DA_COLOR color = {};
  color.type = TF_CT_SYSCOLOR;
  color.nIndex = index;
  return color;
}

#if defined(SUMI_IME_PREVIEW)
TF_DA_COLOR SumiUnderlineColor() {
  // Do not inherit the text color: a host can resolve TF_CT_NONE to white
  // in a dark editor. Keep contrast theme colors when the user needs them.
  HIGHCONTRASTW contrast = {};
  contrast.cbSize = sizeof(contrast);
  const bool high_contrast =
      ::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast,
                              0) &&
      (contrast.dwFlags & HCF_HIGHCONTRASTON);
  return high_contrast ? SystemColor(COLOR_WINDOWTEXT) : CustomColor(0x2878d4);
}
#endif

enum class PendingRomanDisplayMode {
  kCompatibilityFallback,
  kSystemGrayText,
  kSampledColors,
};

struct PendingRomanDisplayState {
  PendingRomanDisplayMode mode =
      PendingRomanDisplayMode::kCompatibilityFallback;
  COLORREF text_color = RGB(0, 0, 0);
  COLORREF background_color = RGB(0, 0, 0);
  bool use_explicit_background = true;
};

struct GeckoDisplayCompatibilityState {
  bool has_background = false;
  bool use_explicit_background = false;
  COLORREF background_color = RGB(0, 0, 0);
};

// ITfDisplayAttributeInfo::GetAttributeInfo() is queried in the host process.
// Keep presentation choices thread-local so independent TSF threads do not
// leak one editor's sampled background into another.
thread_local PendingRomanDisplayState g_pending_roman_display_state;
thread_local GeckoDisplayCompatibilityState
    g_gecko_display_compatibility_state;

TF_DA_COLOR ColorRefColor(const COLORREF color_ref) {
  TF_DA_COLOR color = {};
  color.type = TF_CT_COLORREF;
  color.cr = color_ref;
  return color;
}

TF_DISPLAYATTRIBUTE CreatePendingRomanAttribute() {
  TF_DISPLAYATTRIBUTE attr = kInputAttribute;

  switch (g_pending_roman_display_state.mode) {
    case PendingRomanDisplayMode::kSystemGrayText:
      attr.crText = SystemColor(COLOR_GRAYTEXT);
      attr.crBk = NoColor();
      attr.lsStyle = TF_LS_DOT;
      attr.fBoldLine = FALSE;
      attr.crLine = SystemColor(COLOR_GRAYTEXT);
      break;

    case PendingRomanDisplayMode::kSampledColors:
      attr.crText =
          ColorRefColor(g_pending_roman_display_state.text_color);
      attr.crBk =
          g_pending_roman_display_state.use_explicit_background
              ? ColorRefColor(
                    g_pending_roman_display_state.background_color)
              : NoColor();
      attr.lsStyle = TF_LS_DOT;
      attr.fBoldLine = FALSE;
      attr.crLine = SystemColor(COLOR_GRAYTEXT);
      break;

    case PendingRomanDisplayMode::kCompatibilityFallback:
      // Color-free fallback: Gecko keeps the page background untouched.
      attr.crText = NoColor();
      attr.crBk = NoColor();
      attr.lsStyle = TF_LS_DOT;
      attr.fBoldLine = FALSE;
      attr.crLine = SystemColor(COLOR_GRAYTEXT);
      break;
  }

  attr.bAttr = TF_ATTR_INPUT;
  return attr;
}

std::shared_ptr<const config::Config> ReloadAndGetConfig() {
  // The config dialog runs in another process.  Reload here so that
  // GetAttributeInfo() can pick up newly saved values when TSF asks for
  // updated display attributes.
  config::ConfigHandler::Reload();
  return config::ConfigHandler::GetSharedConfig();
}

TF_DISPLAYATTRIBUTE CreateInputAttributeFromConfig(const config::Config* config) {
  TF_DISPLAYATTRIBUTE attr = kInputAttribute;
  if (config == nullptr) {
    return attr;
  }

  attr.crText =
      config->use_custom_preedit_text_color()
          ? CustomColor(config->preedit_text_color())
          : NoColor();

  attr.crBk =
      config->use_custom_preedit_background_color()
          ? CustomColor(config->preedit_background_color())
          : NoColor();

#if !defined(SUMI_IME_PREVIEW)
  attr.crLine =
      config->use_custom_preedit_underline_color()
          ? CustomColor(config->preedit_underline_color())
          : NoColor();
#endif

  ApplyGeckoDisplayCompatibilityBackground(&attr);
  return attr;
}

TF_DISPLAYATTRIBUTE CreateConvertedAttributeFromConfig(
    const config::Config* config) {
  TF_DISPLAYATTRIBUTE attr = kConvertedAttribute;
  if (config == nullptr) {
    return attr;
  }

  attr.crText =
      config->use_custom_preedit_target_text_color()
          ? CustomColor(config->preedit_target_text_color())
          : NoColor();

  attr.crBk =
      config->use_custom_preedit_target_background_color()
          ? CustomColor(config->preedit_target_background_color())
          : NoColor();

#if !defined(SUMI_IME_PREVIEW)
  attr.crLine =
      config->use_custom_preedit_target_underline_color()
          ? CustomColor(config->preedit_target_underline_color())
          : NoColor();
#endif

  ApplyGeckoDisplayCompatibilityBackground(&attr);
  return attr;
}

TF_DISPLAYATTRIBUTE CreateZenzLiveCorrectionAttributeFromConfig(
    const config::Config* config) {
  TF_DISPLAYATTRIBUTE attr = kConvertedAttribute;
  if (config == nullptr) {
    return attr;
  }

  attr.crText =
      config->use_custom_zenz_live_correction_text_color()
          ? CustomColor(config->zenz_live_correction_text_color())
          : (config->use_custom_preedit_target_text_color()
                 ? CustomColor(config->preedit_target_text_color())
                 : NoColor());

  attr.crBk =
      config->use_custom_zenz_live_correction_background_color()
          ? CustomColor(config->zenz_live_correction_background_color())
          : (config->use_custom_preedit_target_background_color()
                 ? CustomColor(config->preedit_target_background_color())
                 : NoColor());

#if !defined(SUMI_IME_PREVIEW)
  attr.crLine =
      config->use_custom_zenz_live_correction_underline_color()
          ? CustomColor(config->zenz_live_correction_underline_color())
          : (config->use_custom_preedit_target_underline_color()
                 ? CustomColor(config->preedit_target_underline_color())
                 : NoColor());
#endif

  ApplyGeckoDisplayCompatibilityBackground(&attr);
  return attr;
}

#if defined(SUMI_IME_PREVIEW)

// Keep the five legacy Sumi GUIDs for the existing attribute roles. The
// additional script variants must have distinct GUIDs so the host can cache
// them independently, and none are shared with a side-by-side Mozkey install.
constexpr std::array<GUID, kSumiDisplayAttributeCount> kSumiAttributeGuids = {{
    // Input: other, hiragana.
    {0xd0845235, 0x8820, 0x4895, {0xb8, 0x51, 0x66, 0xe4, 0x4b, 0x2a, 0x9e, 0x3b}},
    {0x7edeca4e, 0xb0b3, 0x45be, {0x9a, 0xbd, 0xa5, 0xa8, 0xd8, 0xf0, 0x60, 0xa5}},
    // Focused conversion.
    {0x581874c5, 0x5773, 0x4e1c, {0xbb, 0xdf, 0xbb, 0x95, 0x73, 0xd4, 0xc3, 0x3b}},
    {0x21564d4a, 0xd6e8, 0x44a2, {0xa3, 0xc4, 0x1b, 0x0c, 0x3d, 0xc0, 0xcc, 0xf8}},
    // Zenz correction.
    {0xc51a4609, 0xbce6, 0x46de, {0xb1, 0x55, 0x7d, 0xfe, 0xd8, 0x4c, 0x5a, 0x2a}},
    {0x9a757642, 0xb043, 0x40a3, {0x88, 0x3a, 0x99, 0xcd, 0xc1, 0x75, 0xe6, 0x0c}},
    // Pending Roman input.
    {0x0363e3be, 0x0b3a, 0x4fcb, {0x8e, 0xc3, 0x98, 0x2a, 0x2f, 0x10, 0x05, 0xcd}},
    {0x632953cf, 0x9ab2, 0x48a6, {0xac, 0xbb, 0xfe, 0xe0, 0xef, 0x84, 0x35, 0xe7}},
    // Unfocused conversion.
    {0x68f921ac, 0x6f4f, 0x410d, {0x8b, 0x52, 0xd8, 0x25, 0x3b, 0x3d, 0x90, 0x8b}},
    {0x76f9b2a3, 0x442b, 0x4d20, {0xa2, 0xa2, 0x21, 0x65, 0x62, 0xfd, 0x8d, 0x51}},
    // Manual conversion target.
    {0xb9a03fb1, 0x4366, 0x4cb8, {0x81, 0xa1, 0x1d, 0x78, 0xdd, 0x86, 0x82, 0xe2}},
    {0xade20c04, 0xce75, 0x4a0b, {0x8d, 0x6e, 0xbf, 0x45, 0xcd, 0xbe, 0x9f, 0x76}},
    // Other converted text, input, and pending Roman text in manual conversion.
    {0x66e783ff, 0x4223, 0x4386, {0xa1, 0xe9, 0x90, 0xae, 0xc2, 0x9f, 0x6c, 0x24}},
    {0x5fff2321, 0x31be, 0x438a, {0x81, 0x28, 0xce, 0x1e, 0xe5, 0x68, 0x68, 0x91}},
    {0x7ee5e91d, 0x82b9, 0x48dc, {0x99, 0x60, 0x28, 0xd3, 0x3e, 0x31, 0xa2, 0x40}},
    {0x6c0d49ec, 0x5ccc, 0x45f8, {0xb7, 0x42, 0x1d, 0x8e, 0xb1, 0x74, 0x1a, 0xb4}},
    {0x1456ca97, 0x8100, 0x414e, {0x9e, 0x5c, 0xe2, 0x75, 0x26, 0x0d, 0x6b, 0x8a}},
    {0x1a7f7ebc, 0x182d, 0x42ff, {0x8b, 0x5e, 0x39, 0xde, 0x2b, 0x50, 0x6f, 0x26}},
    // Overlay-owned ranges: keep the normal TSF roles but never draw a line.
    {0xe2c5b68e, 0x6569, 0x48f4, {0x97, 0xf1, 0x64, 0x17, 0x17, 0x49, 0xb4, 0x25}},
    {0x67e57475, 0x59e5, 0x4f85, {0x9e, 0x9d, 0xc7, 0xf5, 0x57, 0xdf, 0xf9, 0x38}},
    {0xe9c9d560, 0xae2f, 0x4c8f, {0xb2, 0x7f, 0xb1, 0x32, 0x55, 0x8e, 0xf0, 0x0c}},
    {0xd5a1d6e4, 0x0864, 0x4222, {0x93, 0xfa, 0x62, 0x61, 0x6a, 0x7f, 0x32, 0xc9}},
    {0xac69c7e3, 0xb8df, 0x49f2, {0xab, 0x32, 0x34, 0x1b, 0x60, 0x80, 0xb5, 0xde}},
}};

constexpr std::array kSumiAttributeDescriptions = {
    kInputDescription, kConvertedDescription, kZenzLiveCorrectionDescription,
    kPendingRomanDescription,
    std::wstring_view(L"TextService Display Attribute Converted Unfocused"),
    std::wstring_view(L"TextService Display Attribute Manual Conversion Target"),
    std::wstring_view(L"TextService Display Attribute Manual Conversion Unfocused"),
    kInputDescription, kPendingRomanDescription};
static_assert(kSumiAttributeDescriptions.size() * 2 == kSumiNativeAttributeCount);

class TipSumiDisplayAttribute final : public TipDisplayAttribute {
 public:
  explicit TipSumiDisplayAttribute(size_t index)
      : TipDisplayAttribute(kSumiAttributeGuids[index], kInputAttribute,
                            index < kSumiNativeAttributeCount
                                ? kSumiAttributeDescriptions[index / 2]
                                : L"Sumi renderer draws this underline"),
        overlay_(index >= kSumiNativeAttributeCount),
        style_{static_cast<SumiPreeditState>(
                   overlay_ ? index - kSumiNativeAttributeCount : index / 2),
               !overlay_ && index % 2 != 0} {}

  STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* attribute) override {
    const auto config = ReloadAndGetConfig();
    TF_DISPLAYATTRIBUTE info = kInputAttribute;
    const auto base_state = GetSumiBasePreeditState(style_.state);
    switch (base_state) {
      case SumiPreeditState::kInput:
        info = CreateInputAttributeFromConfig(config.get());
        break;
      case SumiPreeditState::kFocused:
      case SumiPreeditState::kUnfocused:
        info = CreateConvertedAttributeFromConfig(config.get());
        if (base_state == SumiPreeditState::kUnfocused) {
          info.bAttr = TF_ATTR_CONVERTED;
        }
        break;
      case SumiPreeditState::kLiveCorrection:
        info = CreateZenzLiveCorrectionAttributeFromConfig(config.get());
        break;
      case SumiPreeditState::kPendingRoman:
        info = CreatePendingRomanAttribute();
        break;
      default:
        return E_INVALIDARG;
    }
    const auto underline =
        overlay_ ? SumiUnderline{TF_LS_NONE, 0} : GetSumiUnderline(style_, *config);
    info.lsStyle = underline.line;
    info.fBoldLine = config::IsSumiUnderlineLevelBold(underline.level);
    info.crLine =
        underline.line == TF_LS_NONE ? NoColor() : SumiUnderlineColor();
    return SaveToOutParam(info, attribute);
  }

 private:
  bool overlay_;
  SumiPreeditStyle style_;
};

#elif defined(GOOGLE_JAPANESE_INPUT_BUILD)

// {DDF5CDBA-C3FF-4BAF-B817-CC9210FAD27E}
constexpr GUID kDisplayAttributeInput = {
    0xddf5cdba,
    0xc3ff,
    0x4baf,
    {0xb8, 0x17, 0xcc, 0x92, 0x10, 0xfa, 0xd2, 0x7e}};

// {F829C8C0-0EBB-4D29-BD2F-E413A944B7E4}
constexpr GUID kDisplayAttributeConverted = {
    0xf829c8c0,
    0x0ebb,
    0x4d29,
    {0xbd, 0x2f, 0xe4, 0x13, 0xa9, 0x44, 0xb7, 0xe4}};

// {90D581F4-3D1A-411D-A11F-0ACA7CF9C783}
constexpr GUID kDisplayAttributeZenzLiveCorrection = {
    0x90d581f4,
    0x3d1a,
    0x411d,
    {0xa1, 0x1f, 0x0a, 0xca, 0x7c, 0xf9, 0xc7, 0x83}};

// {08E60AFF-F2EB-461D-A053-67C971B4D6CC}
constexpr GUID kDisplayAttributePendingRoman = {
    0x08e60aff,
    0xf2eb,
    0x461d,
    {0xa0, 0x53, 0x67, 0xc9, 0x71, 0xb4, 0xd6, 0xcc}};

#else  // Mozc/Mozkey

// {84CA1E7E-3020-4D1C-8968-DDA372D1E067}
constexpr GUID kDisplayAttributeInput = {
    0x84ca1e7e,
    0x3020,
    0x4d1c,
    {0x89, 0x68, 0xdd, 0xa3, 0x72, 0xd1, 0xe0, 0x67}};

// {8A4028E5-2DCD-4365-A5DC-71F67E797437}
constexpr GUID kDisplayAttributeConverted = {
    0x8a4028e5,
    0x2dcd,
    0x4365,
    {0xa5, 0xdc, 0x71, 0xf6, 0x7e, 0x79, 0x74, 0x37}};

// {BA4E3A96-8078-41FA-A1BB-72A64C3ED494}
constexpr GUID kDisplayAttributeZenzLiveCorrection = {
    0xba4e3a96,
    0x8078,
    0x41fa,
    {0xa1, 0xbb, 0x72, 0xa6, 0x4c, 0x3e, 0xd4, 0x94}};

// {519662D0-BEF1-459D-BD03-B02F1EF8FD88}
constexpr GUID kDisplayAttributePendingRoman = {
    0x519662d0,
    0xbef1,
    0x459d,
    {0xbd, 0x03, 0xb0, 0x2f, 0x1e, 0xf8, 0xfd, 0x88}};

#endif

}  // namespace

void SetPendingRomanDisplayAttributeSystemGray() {
  g_pending_roman_display_state.mode =
      PendingRomanDisplayMode::kSystemGrayText;
}

void SetGeckoDisplayCompatibilityBackground(
    const COLORREF background_color,
    const bool use_explicit_background) {
  g_gecko_display_compatibility_state.has_background = true;
  g_gecko_display_compatibility_state.use_explicit_background =
      use_explicit_background;
  g_gecko_display_compatibility_state.background_color =
      background_color;
}

void ClearGeckoDisplayCompatibilityBackground() {
  g_gecko_display_compatibility_state =
      GeckoDisplayCompatibilityState();
}

void ApplyGeckoDisplayCompatibilityBackground(
    TF_DISPLAYATTRIBUTE* attribute) {
  if (attribute == nullptr ||
      !g_gecko_display_compatibility_state.has_background ||
      !g_gecko_display_compatibility_state.use_explicit_background) {
    return;
  }
  if (attribute->crText.type != TF_CT_NONE &&
      attribute->crBk.type == TF_CT_NONE) {
    attribute->crBk = ColorRefColor(
        g_gecko_display_compatibility_state.background_color);
  }
}

void SetPendingRomanDisplayAttributeSampledColors(
    const COLORREF text_color, const COLORREF background_color,
    const bool use_explicit_background) {
  g_pending_roman_display_state.mode =
      PendingRomanDisplayMode::kSampledColors;
  g_pending_roman_display_state.text_color = text_color;
  g_pending_roman_display_state.background_color = background_color;
  g_pending_roman_display_state.use_explicit_background =
      use_explicit_background;
}

void SetPendingRomanDisplayAttributeCompatibilityFallback() {
  g_pending_roman_display_state.mode =
      PendingRomanDisplayMode::kCompatibilityFallback;
}

TipDisplayAttribute::TipDisplayAttribute(const GUID& guid,
                                         const TF_DISPLAYATTRIBUTE& attribute,
                                         const std::wstring_view description)
    : guid_(guid),
      description_(description),
      attribute_(attribute),
      original_attribute_(attribute) {}

STDMETHODIMP TipDisplayAttribute::GetGUID(GUID* absl_nullable guid) {
  return SaveToOutParam(guid_, guid);
}

STDMETHODIMP
TipDisplayAttribute::GetDescription(BSTR* absl_nullable description) {
  return SaveToOutParam(MakeUniqueBSTR(description_), description);
}

STDMETHODIMP
TipDisplayAttribute::GetAttributeInfo(
    TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  return SaveToOutParam(attribute_, attribute);
}

STDMETHODIMP
TipDisplayAttribute::SetAttributeInfo(
    const TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  if (attribute == nullptr) {
    return E_INVALIDARG;
  }
  attribute_ = *attribute;
  return S_OK;
}

STDMETHODIMP TipDisplayAttribute::Reset() {
  attribute_ = original_attribute_;
  return S_OK;
}

#if !defined(SUMI_IME_PREVIEW)
TipDisplayAttributeInput::TipDisplayAttributeInput()
    : TipDisplayAttribute(kDisplayAttributeInput, kInputAttribute,
                          kInputDescription) {}

STDMETHODIMP TipDisplayAttributeInput::GetAttributeInfo(
    TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  const auto config = ReloadAndGetConfig();
  return SaveToOutParam(CreateInputAttributeFromConfig(config.get()), attribute);
}

const GUID& TipDisplayAttributeInput::guid() { return kDisplayAttributeInput; }

TipDisplayAttributeConverted::TipDisplayAttributeConverted()
    : TipDisplayAttribute(kDisplayAttributeConverted, kConvertedAttribute,
                          kConvertedDescription) {}

STDMETHODIMP TipDisplayAttributeConverted::GetAttributeInfo(
    TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  const auto config = ReloadAndGetConfig();
  return SaveToOutParam(CreateConvertedAttributeFromConfig(config.get()),
                        attribute);
}

const GUID& TipDisplayAttributeConverted::guid() {
  return kDisplayAttributeConverted;
}

TipDisplayAttributeZenzLiveCorrection::TipDisplayAttributeZenzLiveCorrection()
    : TipDisplayAttribute(kDisplayAttributeZenzLiveCorrection,
                          kConvertedAttribute,
                          kZenzLiveCorrectionDescription) {}

STDMETHODIMP TipDisplayAttributeZenzLiveCorrection::GetAttributeInfo(
    TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  const auto config = ReloadAndGetConfig();
  return SaveToOutParam(
      CreateZenzLiveCorrectionAttributeFromConfig(config.get()), attribute);
}

const GUID& TipDisplayAttributeZenzLiveCorrection::guid() {
  return kDisplayAttributeZenzLiveCorrection;
}

TipDisplayAttributePendingRoman::TipDisplayAttributePendingRoman()
    : TipDisplayAttribute(kDisplayAttributePendingRoman,
                          CreatePendingRomanAttribute(),
                          kPendingRomanDescription) {}

STDMETHODIMP TipDisplayAttributePendingRoman::GetAttributeInfo(
    TF_DISPLAYATTRIBUTE* absl_nullable attribute) {
  return SaveToOutParam(CreatePendingRomanAttribute(), attribute);
}

const GUID& TipDisplayAttributePendingRoman::guid() {
  return kDisplayAttributePendingRoman;
}

#else

SumiPreeditState GetSumiPreeditState(const commands::Output& output,
                                    const commands::Preedit::Segment& segment) {
  using Segment = commands::Preedit::Segment;
  const bool manual = output.preedit().is_manual_conversion();
  if (segment.is_pending_roman()) {
    return manual ? SumiPreeditState::kManualPendingRoman
                  : SumiPreeditState::kPendingRoman;
  }
  if (segment.annotation() == Segment::HIGHLIGHT) {
    if (manual) {
      return SumiPreeditState::kManualTarget;
    }
    if (segment.is_converted() && output.zenz_live_correction_applied()) {
      return SumiPreeditState::kLiveCorrection;
    }
    return SumiPreeditState::kFocused;
  }
  if (segment.is_converted()) {
    return manual ? SumiPreeditState::kManualUnfocused
                  : SumiPreeditState::kUnfocused;
  }
  if (segment.annotation() == Segment::UNDERLINE) {
    return manual ? SumiPreeditState::kManualInput : SumiPreeditState::kInput;
  }
  return SumiPreeditState::kNone;
}

void VisitSumiPreeditRuns(
    SumiPreeditState state, std::wstring_view text,
    absl::FunctionRef<bool(size_t, size_t, SumiPreeditStyle)> visit) {
  if (state == SumiPreeditState::kNone || text.empty()) {
    return;
  }
  bool hiragana_run = false;
  size_t begin = 0;
  for (size_t i = 0; i < text.size();) {
    const size_t glyph_start = i;
    char32_t codepoint = text[i++];
    if (IS_HIGH_SURROGATE(codepoint) && i < text.size() &&
        IS_LOW_SURROGATE(text[i])) {
      codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (text[i++] - 0xdc00);
    }
    // A decomposed voice mark or variation selector belongs to its base
    // glyph. The shared kana long vowel mark follows the preceding kana.
    const bool inherits_script =
        (0x3099 <= codepoint && codepoint <= 0x309a) ||
        (0xfe00 <= codepoint && codepoint <= 0xfe0f) ||
        (0xe0100 <= codepoint && codepoint <= 0xe01ef) || codepoint == U'ー';
    const bool hiragana = inherits_script && glyph_start > 0
                              ? hiragana_run
                              : Util::GetScriptType(codepoint) == Util::HIRAGANA;
    if (glyph_start != 0 && hiragana != hiragana_run) {
      if (!visit(begin, glyph_start, {state, hiragana_run})) {
        return;
      }
      begin = glyph_start;
    }
    hiragana_run = hiragana;
  }
  visit(begin, text.size(), {state, hiragana_run});
}

SumiUnderline GetSumiUnderline(SumiPreeditStyle style,
                               const config::Config& config) {
  if (style.state == SumiPreeditState::kNone ||
      !config.sumi_show_preedit_underlines() ||
      (style.hiragana && !config.sumi_show_unconverted_underline())) {
    return {TF_LS_NONE, 0};
  }
  const auto base_state = GetSumiBasePreeditState(style.state);
  const uint32_t level =
      base_state != style.state
          ? config::SumiUnderlineLevelFromBold(
                style.state == SumiPreeditState::kManualTarget &&
                config.sumi_emphasize_conversion_target())
          : config::ResolveSumiUnderlineLevel(
                style.hiragana ? config.sumi_hiragana_underline_level()
                               : config.sumi_other_underline_level(),
                style.hiragana ? config.sumi_bold_hiragana_underline()
                               : config.sumi_bold_converted_underline());
  const auto line = base_state == SumiPreeditState::kPendingRoman
                        ? TF_LS_DOT
                    : style.hiragana && config.sumi_dashed_hiragana_underline()
                        ? TF_LS_DASH
                        : TF_LS_SOLID;
  return {line, level};
}

bool WantsSumiUnderlineOverlay(SumiPreeditStyle style,
                               const config::Config& config) {
  const auto underline = GetSumiUnderline(style, config);
  return underline.line != TF_LS_NONE &&
         (underline.line == TF_LS_DASH ||
          (style.hiragana ? config.has_sumi_hiragana_underline_level()
                          : config.has_sumi_other_underline_level()));
}

bool HasSumiUnderlineFallback(const commands::Output& output, uint32_t styles,
                              const config::Config& config) {
  if (styles == 0 || !config.sumi_show_preedit_underlines()) {
    return false;
  }
  for (const auto& segment : output.preedit().segment()) {
    const auto state = GetSumiPreeditState(output, segment);
    if ((styles & (SumiPreeditStyle{state, false}.bit() |
                   SumiPreeditStyle{state, true}.bit())) == 0) {
      continue;
    }
    bool needed = false;
    VisitSumiPreeditRuns(state, Utf8ToWide(segment.value()),
                        [&](size_t, size_t, SumiPreeditStyle style) {
                          needed = (styles & style.bit()) != 0 &&
                                   GetSumiUnderline(style, config).line != TF_LS_NONE;
                          return !needed;
                        });
    if (needed) {
      return true;
    }
  }
  return false;
}

const GUID& GetSumiDisplayAttributeGuid(size_t index) {
  return kSumiAttributeGuids[index];
}

wil::com_ptr_nothrow<ITfDisplayAttributeInfo> MakeSumiDisplayAttribute(
    size_t index) {
  return MakeComPtr<TipSumiDisplayAttribute>(index);
}

#endif  // !defined(SUMI_IME_PREVIEW)

}  // namespace tsf
}  // namespace win32
}  // namespace mozc
