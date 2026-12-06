// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_CONFIG_MODE_ICON_SIZE_H_
#define SUMI_CONFIG_MODE_ICON_SIZE_H_

#include <cstdint>

namespace mozc::config {
inline constexpr uint32_t kSumiModeIconMinPercent = 75;
inline constexpr uint32_t kSumiModeIconMaxPercent = 125;
inline constexpr uint32_t kSumiModeIconDefaultPercent = 100;

constexpr bool IsSumiModeIconSizeValid(uint32_t percent) {
  return percent >= kSumiModeIconMinPercent &&
         percent <= kSumiModeIconMaxPercent;
}
}  // namespace mozc::config

#endif  // SUMI_CONFIG_MODE_ICON_SIZE_H_
