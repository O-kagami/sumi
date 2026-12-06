// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_BASE_BUNDLED_FONT_H_
#define SUMI_WIN32_BASE_BUNDLED_FONT_H_

#include <cstdint>
#include <string>

namespace mozc::win32 {

// An absolute path anchored to the loaded Sumi module, not the app hosting the
// TIP or its working directory. Empty for system fonts or invalid choices.
std::wstring SumiBundledFontPath(int32_t family, uint32_t weight);
std::wstring SumiGdiFontName(int32_t family, uint32_t weight);

// GDI taskbar glyphs can use a local font without installing it system-wide.
class SumiPrivateGdiFont {
 public:
  explicit SumiPrivateGdiFont(std::wstring path);
  SumiPrivateGdiFont(const SumiPrivateGdiFont&) = delete;
  SumiPrivateGdiFont& operator=(const SumiPrivateGdiFont&) = delete;
  ~SumiPrivateGdiFont();
  bool loaded() const { return !path_.empty(); }

 private:
  std::wstring path_;
};

}  // namespace mozc::win32

#endif  // SUMI_WIN32_BASE_BUNDLED_FONT_H_
