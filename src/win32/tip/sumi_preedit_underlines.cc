// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/tip/sumi_preedit_underlines.h"

#include <wil/com.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "base/win32/wide_char.h"
#include "config/sumi_underline_level.h"
#include "protocol/config.pb.h"
#include "win32/tip/tip_display_attributes.h"
#include "win32/tip/tip_range_util.h"

namespace mozc::win32::tsf {
namespace {

LONG CrossAxisExtent(const RECT& rect, bool vertical) {
  return vertical ? rect.right - rect.left : rect.bottom - rect.top;
}

// Extents for a range can be unions across multiple lines. If a host reports
// only the first character, independently measure the last character as well.
// Ignore coordinates from a clipped line rather than drawing across a wrap.
bool VisitBoxes(GetPreeditBounds get_bounds, const RECT& document, bool vertical,
                LONG max_line_extent, LONG start, std::wstring_view text,
                int& budget, absl::FunctionRef<void(const RECT&)> visit) {
  if (text.empty() || budget == 0) {
    return false;
  }
  --budget;
  const LONG end = start + static_cast<LONG>(text.size());
  const auto whole = get_bounds(start, end);
  if (!whole || ::IsRectEmpty(&whole->rect)) {
    return false;
  }

  RECT rect = whole->rect;
  bool can_draw =
      !whole->clipped && CrossAxisExtent(rect, vertical) <= max_line_extent;
  size_t last = text.size() - 1;
  if (last > 0 && IS_LOW_SURROGATE(text[last])) {
    --last;
  }
  if (can_draw && last != 0) {
    if (budget == 0) {
      return false;
    }
    --budget;
    const auto tail = get_bounds(start + static_cast<LONG>(last), end);
    if (!tail || ::IsRectEmpty(&tail->rect)) {
      return false;
    }
    RECT combined{};
    ::UnionRect(&combined, &rect, &tail->rect);
    can_draw = !tail->clipped &&
               CrossAxisExtent(combined, vertical) <= max_line_extent &&
               (vertical ? rect.left < tail->rect.right &&
                               tail->rect.left < rect.right
                         : rect.top < tail->rect.bottom &&
                               tail->rect.top < rect.bottom);
    rect = combined;
  }

  if (can_draw) {
    RECT visible{};
    if (!::IntersectRect(&visible, &rect, &document) ||
        (vertical ? visible.right != rect.right
                  : visible.bottom != rect.bottom)) {
      return false;
    }
    visit(visible);
    return ::EqualRect(&visible, &rect) != FALSE;
  }

  size_t split = text.size() / 2;
  if (split > 0 && IS_LOW_SURROGATE(text[split])) {
    --split;
  }
  if (split == 0) {
    return false;
  }
  const bool first =
      VisitBoxes(get_bounds, document, vertical, max_line_extent, start,
                 text.substr(0, split), budget, visit);
  const bool second =
      VisitBoxes(get_bounds, document, vertical, max_line_extent,
                 start + static_cast<LONG>(split), text.substr(split), budget,
                 visit);
  return first && second;
}

}  // namespace

std::optional<PreeditRangeBounds> GetPreeditRangeBounds(
    ITfContextView* view, TfEditCookie cookie, ITfRange* composition,
    LONG start, LONG end) {
  wil::com_ptr_nothrow<ITfRange> range;
  LONG shifted = 0;
  if (FAILED(composition->Clone(&range)) || !range ||
      FAILED(range->Collapse(cookie, TF_ANCHOR_START)) ||
      FAILED(range->ShiftEnd(cookie, end, &shifted, nullptr)) ||
      shifted != end ||
      FAILED(range->ShiftStart(cookie, start, &shifted, nullptr)) ||
      shifted != start ||
      !TipRangeUtil::IsRangeCovered(cookie, range.get(), composition)) {
    return std::nullopt;
  }
  RECT bounds{};
  BOOL clipped = FALSE;
  if (view->GetTextExt(cookie, range.get(), &bounds, &clipped) != S_OK) {
    return std::nullopt;
  }
  return PreeditRangeBounds{bounds, clipped != FALSE};
}

bool CanPlaceSumiUnderline(const RECT& document, bool vertical, LONG start,
                           std::wstring_view text, GetPreeditBounds get_bounds,
                           int& budget) {
  if (text.empty() || budget == 0) {
    return false;
  }
  const LONG first_size =
      text.size() > 1 && IS_HIGH_SURROGATE(text[0]) && IS_LOW_SURROGATE(text[1])
          ? 2
          : 1;
  --budget;
  const auto first = get_bounds(start, start + first_size);
  if (!first || first->clipped || ::IsRectEmpty(&first->rect)) {
    return false;
  }
  const LONG line_extent = CrossAxisExtent(first->rect, vertical);
  if (line_extent <= 0 || line_extent > 1024) {
    return false;
  }
  // Some stores return the same caret rectangle for every range. It is not
  // enough to take over a multi-character underline in that case.
  bool varies_with_range = text.size() == static_cast<size_t>(first_size);
  const bool complete = VisitBoxes(
      get_bounds, document, vertical, line_extent + line_extent / 2, start,
      text, budget, [&](const RECT& bounds) {
        varies_with_range |= !::EqualRect(&first->rect, &bounds);
      });
  return complete && varies_with_range;
}

void AddSumiPreeditUnderlines(
    const commands::Output& output, uint32_t fallback_styles,
    const config::Config& config, const RECT& document, bool vertical,
    LONG line_extent, GetPreeditBounds get_bounds,
    commands::RendererCommand& command,
    absl::Span<const std::pair<LONG, LONG>> overlay_ranges) {
  if ((fallback_styles == 0 && overlay_ranges.empty()) ||
      !config.sumi_show_preedit_underlines() ||
      line_extent <= 0 || line_extent > 1024) {
    return;
  }
  LONG offset = 0;
  // Geometry queries are made under the host's edit lock, so cap the work.
  int budget = kSumiUnderlineGeometryBudget;
  for (const auto& segment : output.preedit().segment()) {
    const std::wstring text = Utf8ToWide(segment.value());
    if (text.size() >
        static_cast<size_t>(std::numeric_limits<LONG>::max() - offset)) {
      break;
    }
    const auto state = GetSumiPreeditState(output, segment);
    VisitSumiPreeditRuns(
        state, text, [&](size_t begin, size_t end, SumiPreeditStyle style) {
          const LONG start = offset + static_cast<LONG>(begin);
          const LONG finish = offset + static_cast<LONG>(end);
          if ((fallback_styles & style.bit()) == 0 &&
              std::find(overlay_ranges.begin(), overlay_ranges.end(),
                        std::pair{start, finish}) == overlay_ranges.end()) {
            return true;
          }
          const auto stroke = GetSumiUnderline(style, config);
          if (stroke.line == TF_LS_NONE) {
            return true;
          }
          const auto base_state = GetSumiBasePreeditState(state);
          const bool target = base_state == SumiPreeditState::kFocused ||
                              base_state == SumiPreeditState::kLiveCorrection;
          VisitBoxes(get_bounds, document, vertical,
                     line_extent + line_extent / 2, start,
                     std::wstring_view(text).substr(begin, end - begin), budget,
                     [&](const RECT& visible) {
                       auto* underline = command.add_preedit_underlines();
                       underline->set_focused(target);
                       underline->set_converted(
                           target || base_state == SumiPreeditState::kUnfocused);
                       underline->set_level(stroke.level);
                       underline->set_bold(
                           config::IsSumiUnderlineLevelBold(stroke.level));
                       underline->set_dotted(stroke.line == TF_LS_DOT);
                       underline->set_dashed(stroke.line == TF_LS_DASH);
                       auto* bounds = underline->mutable_bounds();
                       bounds->set_left(visible.left);
                       bounds->set_top(visible.top);
                       bounds->set_right(visible.right);
                       bounds->set_bottom(visible.bottom);
                     });
          return budget != 0;
        });
    offset += static_cast<LONG>(text.size());
    if (budget == 0) {
      break;
    }
  }
}

}  // namespace mozc::win32::tsf
