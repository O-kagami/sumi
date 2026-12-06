// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_CONFIG_UNDERLINE_LEVEL_H_
#define SUMI_CONFIG_UNDERLINE_LEVEL_H_

#include <cstdint>

namespace mozc::config {
inline constexpr uint32_t kSumiThinUnderline = 1;
inline constexpr uint32_t kSumiThickUnderline = 10;

constexpr bool IsSumiUnderlineLevelValid(uint32_t level) {
  return level >= kSumiThinUnderline && level <= kSumiThickUnderline;
}

constexpr uint32_t SumiUnderlineLevelFromBold(bool bold) {
  return bold ? kSumiThickUnderline : kSumiThinUnderline;
}

constexpr uint32_t ResolveSumiUnderlineLevel(uint32_t level, bool legacy_bold) {
  return IsSumiUnderlineLevelValid(level)
             ? level
             : SumiUnderlineLevelFromBold(legacy_bold);
}

// TSF and older clients can only distinguish thin from bold.
constexpr bool IsSumiUnderlineLevelBold(uint32_t level) {
  return level > (kSumiThinUnderline + kSumiThickUnderline) / 2;
}
}  // namespace mozc::config

#endif  // SUMI_CONFIG_UNDERLINE_LEVEL_H_
