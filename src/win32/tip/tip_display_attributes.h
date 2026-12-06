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

#ifndef MOZC_WIN32_TIP_TIP_DISPLAY_ATTRIBUTES_H_
#define MOZC_WIN32_TIP_TIP_DISPLAY_ATTRIBUTES_H_

#include <msctf.h>
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "protocol/commands.pb.h"
#include "win32/tip/tip_dll_module.h"

namespace mozc {
namespace config {
class Config;
}
namespace win32 {
namespace tsf {

// Defines the base class of the display attributes used in this module.
class TipDisplayAttribute : public TipComImplements<ITfDisplayAttributeInfo> {
 public:
  // ITfDisplayAttributeInfo interface methods
  STDMETHODIMP GetGUID(GUID* absl_nullable guid) override;
  STDMETHODIMP GetDescription(BSTR* absl_nullable description) override;
  STDMETHODIMP
  GetAttributeInfo(TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;
  STDMETHODIMP
  SetAttributeInfo(const TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;
  STDMETHODIMP Reset() override;

 protected:
  TipDisplayAttribute(const GUID& guid, const TF_DISPLAYATTRIBUTE& attribute,
                      std::wstring_view description);

 private:
  GUID guid_;
  std::wstring description_;
  TF_DISPLAYATTRIBUTE attribute_;
  TF_DISPLAYATTRIBUTE original_attribute_;
};

#if !defined(SUMI_IME_PREVIEW)
// Represents the display attributes for input characters.
class TipDisplayAttributeInput : public TipDisplayAttribute {
 public:
  TipDisplayAttributeInput();

  STDMETHODIMP
  GetAttributeInfo(TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;

  static const GUID& guid();
};

// Represents the display attributes for converted characters.
class TipDisplayAttributeConverted : public TipDisplayAttribute {
 public:
  TipDisplayAttributeConverted();

  STDMETHODIMP
  GetAttributeInfo(TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;

  static const GUID& guid();
};

// Represents an applied Zenz live-correction preedit on Windows TSF.
class TipDisplayAttributeZenzLiveCorrection : public TipDisplayAttribute {
 public:
  TipDisplayAttributeZenzLiveCorrection();

  STDMETHODIMP
  GetAttributeInfo(TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;

  static const GUID& guid();
};

// Represents the display attributes for unresolved trailing Roman input.
class TipDisplayAttributePendingRoman : public TipDisplayAttribute {
 public:
  TipDisplayAttributePendingRoman();

  STDMETHODIMP
  GetAttributeInfo(TF_DISPLAYATTRIBUTE* absl_nullable attribute) override;

  static const GUID& guid();
};
#else

// Manual conversion uses separate TSF atoms so hosts don't apply the ordinary
// per-script weights to text outside the selected clause.
enum class SumiPreeditState {
  kInput,
  kFocused,
  kLiveCorrection,
  kPendingRoman,
  kUnfocused,
  kManualTarget,
  kManualUnfocused,
  kManualInput,
  kManualPendingRoman,
  kNone,
};

constexpr SumiPreeditState GetSumiBasePreeditState(SumiPreeditState state) {
  switch (state) {
    case SumiPreeditState::kManualTarget:
      return SumiPreeditState::kFocused;
    case SumiPreeditState::kManualUnfocused:
      return SumiPreeditState::kUnfocused;
    case SumiPreeditState::kManualInput:
      return SumiPreeditState::kInput;
    case SumiPreeditState::kManualPendingRoman:
      return SumiPreeditState::kPendingRoman;
    default:
      return state;
  }
}

struct SumiPreeditStyle {
  SumiPreeditState state;
  bool hiragana;

  constexpr size_t index() const {
    return 2 * static_cast<size_t>(state) + hiragana;
  }
  constexpr uint32_t bit() const { return uint32_t{1} << index(); }
  bool operator==(const SumiPreeditStyle&) const = default;
};
inline constexpr size_t kSumiNativeAttributeCount =
    2 * static_cast<size_t>(SumiPreeditState::kNone);
inline constexpr size_t kSumiDisplayAttributeCount =
    kSumiNativeAttributeCount +
    static_cast<size_t>(SumiPreeditState::kUnfocused) + 1;
static_assert(kSumiDisplayAttributeCount <= 32);

constexpr size_t SumiOverlayAttributeIndex(SumiPreeditState state) {
  return kSumiNativeAttributeCount +
         static_cast<size_t>(GetSumiBasePreeditState(state));
}

struct SumiUnderline {
  TF_DA_LINESTYLE line;
  uint32_t level;
};

SumiPreeditState GetSumiPreeditState(const commands::Output& output,
                                    const commands::Preedit::Segment& segment);

// Offsets are relative to the clause and measured in UTF-16 code units.
// Return false from the visitor to stop visiting runs.
void VisitSumiPreeditRuns(
    SumiPreeditState state, std::wstring_view text,
    absl::FunctionRef<bool(size_t, size_t, SumiPreeditStyle)> visit);
SumiUnderline GetSumiUnderline(SumiPreeditStyle style,
                               const config::Config& config);
bool WantsSumiUnderlineOverlay(SumiPreeditStyle style,
                               const config::Config& config);

bool HasSumiUnderlineFallback(const commands::Output& output, uint32_t styles,
                              const config::Config& config);

const GUID& GetSumiDisplayAttributeGuid(size_t index);
wil::com_ptr_nothrow<ITfDisplayAttributeInfo> MakeSumiDisplayAttribute(
    size_t index);

#endif  // !defined(SUMI_IME_PREVIEW)

// Selects the visual presentation used for unresolved trailing romaji.
// These setters are process-local and affect only the pending-romaji display
// attribute.  The compatibility fallback intentionally avoids foreground and
// background colors so Gecko cannot synthesize a field-colored background.
// Per-thread Gecko compatibility state for the currently active TSF context.
// When |use_explicit_background| is false, foreground-only behavior is
// preserved. When true, foreground-only input/converted attributes receive the
// sampled editor background to avoid Gecko's synthesized Field rectangle.
void SetGeckoDisplayCompatibilityBackground(
    COLORREF background_color, bool use_explicit_background);
void ClearGeckoDisplayCompatibilityBackground();
void ApplyGeckoDisplayCompatibilityBackground(
    TF_DISPLAYATTRIBUTE* attribute);

void SetPendingRomanDisplayAttributeSystemGray();
void SetPendingRomanDisplayAttributeSampledColors(
    COLORREF text_color, COLORREF background_color,
    bool use_explicit_background);
void SetPendingRomanDisplayAttributeCompatibilityFallback();

}  // namespace tsf
}  // namespace win32
}  // namespace mozc

#endif  // MOZC_WIN32_TIP_TIP_DISPLAY_ATTRIBUTES_H_
