// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_CONFIG_INPUT_MODES_H_
#define SUMI_CONFIG_INPUT_MODES_H_

#include <cstdint>

namespace mozc::config {

// The stored bits follow commands::CompositionMode (DIRECT through
// HALF_KATAKANA). Keep this header usable by the MSBuild settings app.
inline constexpr int kSumiInputModeCount = 6;
inline constexpr uint32_t kSumiAllInputModes = (1u << kSumiInputModeCount) - 1;
inline constexpr uint32_t kSumiDirectMode = 1u;
inline constexpr uint32_t kSumiActiveInputModes =
    kSumiAllInputModes & ~kSumiDirectMode;

constexpr uint32_t SumiInputModeBit(int mode) {
  return mode >= 0 && mode < kSumiInputModeCount ? 1u << mode : 0u;
}

// Options under 「半角英数字」: DIRECT passthrough and HALF_ASCII conversion.
inline constexpr uint32_t kSumiHalfAsciiModes =
    kSumiDirectMode | SumiInputModeBit(3);

constexpr bool IsSumiInputModeMaskValid(uint32_t modes) {
  return (modes & ~kSumiAllInputModes) == 0 &&
         (modes & kSumiActiveInputModes) != 0;
}

constexpr bool IsSumiInputModeEnabled(uint32_t modes, int mode) {
  return (modes & SumiInputModeBit(mode)) != 0;
}

// Prefer hiragana when a requested or saved mode is disabled. Direct input
// is not a fallback when the user turns the IME on.
constexpr int ResolveSumiActiveInputMode(uint32_t modes, int requested) {
  if (requested > 0 && IsSumiInputModeEnabled(modes, requested)) {
    return requested;
  }
  for (int mode = 1; mode < kSumiInputModeCount; ++mode) {
    if (IsSumiInputModeEnabled(modes, mode)) {
      return mode;
    }
  }
  return 1;  // Robust to an unnormalized config with no active mode.
}

}  // namespace mozc::config

#endif  // SUMI_CONFIG_INPUT_MODES_H_
