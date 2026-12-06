// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_TIP_PREEDIT_UNDERLINES_H_
#define SUMI_WIN32_TIP_PREEDIT_UNDERLINES_H_

#include <msctf.h>
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "absl/functional/function_ref.h"
#include "absl/types/span.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"

namespace mozc::config {
class Config;
}

namespace mozc::win32::tsf {

struct PreeditRangeBounds {
  RECT rect;
  bool clipped;
};

using GetPreeditBounds =
    absl::FunctionRef<std::optional<PreeditRangeBounds>(LONG, LONG)>;
inline constexpr int kSumiUnderlineGeometryBudget = 64;

std::optional<PreeditRangeBounds> GetPreeditRangeBounds(
    ITfContextView* view, TfEditCookie cookie, ITfRange* composition,
    LONG start, LONG end);

// Require geometry for the full run before suppressing its native underline.
bool CanPlaceSumiUnderline(const RECT& document, bool vertical, LONG start,
                           std::wstring_view text, GetPreeditBounds get_bounds,
                           int& budget);

// Draw unresolved styles and the exact ranges we switched to renderer drawing.
// Ranges are UTF-16 offsets into the composition, not a copy of its text.
void AddSumiPreeditUnderlines(
    const commands::Output& output, uint32_t fallback_styles,
    const config::Config& config, const RECT& document, bool vertical,
    LONG line_extent, GetPreeditBounds get_bounds,
    commands::RendererCommand& command,
    absl::Span<const std::pair<LONG, LONG>> overlay_ranges = {});

}  // namespace mozc::win32::tsf

#endif  // SUMI_WIN32_TIP_PREEDIT_UNDERLINES_H_
