// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/base/sumi_bundled_font.h"

#include <windows.h>

#include <filesystem>
#include <string_view>
#include <utility>

#include "base/win32/wide_char.h"
#include "config/sumi_font_catalog.h"

namespace mozc::win32 {
namespace {

std::wstring BundledFontDirectory() {
  HMODULE module = nullptr;
  if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&BundledFontDirectory),
                           &module)) {
    return {};
  }
  std::wstring file(32768, L'\0');
  const DWORD length =
      ::GetModuleFileNameW(module, file.data(), static_cast<DWORD>(file.size()));
  if (length == 0 || length >= file.size()) {
    return {};
  }
  file.resize(length);
  return (std::filesystem::path(file).parent_path() / L"fonts").native();
}

constexpr std::wstring_view BundledWeightName(uint32_t weight) {
  switch (weight) {
    case 300: return L"Light";
    case 500: return L"Medium";
    case 700: return L"Bold";
    case 900: return L"Black";
    default: return L"Regular";
  }
}

constexpr DWORD kPrivateFontFlags = FR_PRIVATE | FR_NOT_ENUM;

}  // namespace

std::wstring SumiBundledFontPath(int32_t family, uint32_t weight) {
  const auto* font = config::FindSumiFont(family);
  if (font == nullptr || font->file_stem.empty() ||
      !config::IsSumiTypefaceValid(family, weight)) {
    return {};
  }
  static const std::wstring directory = BundledFontDirectory();
  if (directory.empty()) {
    return {};
  }
  return std::wstring(directory)
      .append(L"\\").append(font->file_stem).append(L"-")
      .append(BundledWeightName(weight)).append(L".ttf");
}

std::wstring SumiGdiFontName(int32_t family, uint32_t weight) {
  const auto* font = config::FindSumiFont(family);
  if (font == nullptr) {
    return {};
  }
  std::wstring name = Utf8ToWide(font->name);
  // GDI uses OpenType's legacy family name for these unlinked weights.
  if ((font->file_stem == L"ZenKakuGothicNew" ||
       font->file_stem == L"ZenKakuGothicAntique") &&
      (weight == 300 || weight == 500 || weight == 900)) {
    return name.append(L" ").append(BundledWeightName(weight));
  }
  if (font->name == "Yu Gothic") {
    if (weight == 0 || weight == 500) {
      return name.append(L" Medium");
    }
    if (weight == 300) {
      return name.append(L" Light");
    }
  }
  if (font->name == "Yu Gothic UI" && (weight == 0 || weight == 300)) {
    return name.append(L" Light");
  }
  return name;
}

SumiPrivateGdiFont::SumiPrivateGdiFont(std::wstring path)
    : path_(std::move(path)) {
  if (path_.empty() ||
      ::AddFontResourceExW(path_.c_str(), kPrivateFontFlags, nullptr) == 0) {
    path_.clear();
  }
}

SumiPrivateGdiFont::~SumiPrivateGdiFont() {
  if (!path_.empty()) {
    ::RemoveFontResourceExW(path_.c_str(), kPrivateFontFlags, nullptr);
  }
}

}  // namespace mozc::win32
