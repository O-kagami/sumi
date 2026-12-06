// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef MOZC_WIN32_BASE_SUMI_DIAGNOSTIC_LOG_H_
#define MOZC_WIN32_BASE_SUMI_DIAGNOSTIC_LOG_H_

#include <windows.h>

#include <cstdint>
#include <string>

namespace mozc::win32::sumi_diagnostics {

// Only fixed events and numeric status/mode values can be recorded. No input,
// candidate text, key codes, paths, app names, or private-input flags.
enum class Event {
  kProfileStatus,
  kTipActivation,
  kBrandResource,
  kLangBarManager,
  kLangBarInit,
  kModeButtonInit,
  kModeButtonAdd,
  kModeSinkAttached,
  kModeIcon,
  kModeChanged,
  kModeEnabled,
  kModeClick,
  kTsfConversionChanged,
  kTsfOpenCloseChanged,
};

struct State {
  std::wstring directory;
  bool recording = false;
  bool has_log = false;
};

HRESULT ReadState(State& state) noexcept;
HRESULT SetRecording(bool recording) noexcept;

// Best effort. Never creates a log or propagates errors to the input host.
// Call outside DllMain and only at taskbar/IME state transitions.
void Record(Event event, HRESULT status, uint32_t detail = 0) noexcept;

}  // namespace mozc::win32::sumi_diagnostics

#endif  // MOZC_WIN32_BASE_SUMI_DIAGNOSTIC_LOG_H_
