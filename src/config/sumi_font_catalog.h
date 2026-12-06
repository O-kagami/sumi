// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_CONFIG_FONT_CATALOG_H_
#define SUMI_CONFIG_FONT_CATALOG_H_

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace mozc::config {

// Indexed by Config::WindowsImeModeFont; append, never reorder. The settings
// app also uses this catalog without linking protobuf. Weight 0 is automatic.
struct SumiFontFamily {
  std::string_view name;
  std::wstring_view label;
  std::wstring_view file_stem;  // Empty for a Windows system font.
  uint16_t weights;
};

constexpr uint16_t SumiFontWeights(std::initializer_list<int> hundreds) {
  uint16_t result = 0;
  for (const int digit : hundreds) {
    result |= 1u << digit;
  }
  return result;
}

inline constexpr int32_t kSumiSystemCandidateFont = -1;
inline constexpr int32_t kSumiLegacyModeFontCount = 5;
inline constexpr std::array<SumiFontFamily, 8> kSumiFontFamilies{{
    {"Yu Gothic", L"游ゴシック", L"", SumiFontWeights({3, 4, 5, 7})},
    {"Meiryo", L"メイリオ", L"", SumiFontWeights({4, 7})},
    {"Yu Mincho", L"游明朝", L"", SumiFontWeights({3, 4, 6})},
    {"MS Gothic", L"ＭＳ ゴシック", L"", SumiFontWeights({4})},
    {"Yu Gothic UI", L"游ゴシック UI", L"", SumiFontWeights({3, 4, 6, 7})},
    {"Zen Kaku Gothic New", L"Zen Kaku Gothic New", L"ZenKakuGothicNew",
     SumiFontWeights({3, 4, 5, 7, 9})},
    {"Zen Kaku Gothic Antique", L"Zen Kaku Gothic Antique",
     L"ZenKakuGothicAntique", SumiFontWeights({3, 4, 5, 7, 9})},
    {"BIZ UDGothic", L"BIZ UDGothic", L"BIZUDGothic", SumiFontWeights({4, 7})},
}};

constexpr const SumiFontFamily* FindSumiFont(int32_t id) {
  return id >= 0 && id < static_cast<int32_t>(kSumiFontFamilies.size())
             ? &kSumiFontFamilies[id]
             : nullptr;
}

constexpr int32_t FindSumiFontId(std::string_view name) {
  for (int32_t id = 0; id < static_cast<int32_t>(kSumiFontFamilies.size()); ++id) {
    if (kSumiFontFamilies[id].name == name) {
      return id;
    }
  }
  return kSumiSystemCandidateFont;
}

constexpr bool IsSumiTypefaceValid(int32_t id, uint32_t weight) {
  const auto* family = FindSumiFont(id);
  return family != nullptr &&
         (weight == 0 ||
          (weight >= 100 && weight <= 900 && weight % 100 == 0 &&
           (family->weights & (1u << (weight / 100))) != 0));
}

constexpr bool IsSumiCandidateTypefaceValid(int32_t id, uint32_t weight) {
  return (id == kSumiSystemCandidateFont && weight == 0) ||
         (weight != 0 && IsSumiTypefaceValid(id, weight));
}

}  // namespace mozc::config

#endif  // SUMI_CONFIG_FONT_CATALOG_H_
