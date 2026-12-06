// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef SUMI_WIN32_BASE_MODE_ICON_NOTIFICATION_H_
#define SUMI_WIN32_BASE_MODE_ICON_NOTIFICATION_H_

#include <windows.h>

namespace mozc::win32 {

// Invalidation only. The receiver reads the saved Sumi config, not message
// arguments. Windows may block the broadcast across integrity levels.
inline UINT SumiModeIconAppearanceChangedMessage() {
#if defined(SUMI_MSIX_INPUT_TEST)
  static const UINT message =
      ::RegisterWindowMessageW(L"SumiMsixInputTest.IME.ModeIconFontChanged");
#else
  // Leave the message string compatible with a host still running the old TIP.
  static const UINT message =
      ::RegisterWindowMessageW(L"Sumi.IME.ModeIconFontChanged");
#endif
  return message;
}

}  // namespace mozc::win32

#endif  // SUMI_WIN32_BASE_MODE_ICON_NOTIFICATION_H_
