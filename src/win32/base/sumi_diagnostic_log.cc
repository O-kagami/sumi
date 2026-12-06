// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/base/sumi_diagnostic_log.h"

#include <windows.h>
#include <wil/resource.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <utility>

#include "base/system_util.h"
#include "base/win32/wide_char.h"

namespace mozc::win32::sumi_diagnostics {
namespace {

namespace fs = std::filesystem;
constexpr wchar_t kActiveLog[] = L"taskbar-active.log";
constexpr wchar_t kCompletedLog[] = L"taskbar.log";
constexpr DWORD kMaxLogBytes = 256 * 1024;
#if defined(SUMI_MSIX_INPUT_TEST)
constexpr char kVariant[] = "msix-test";
#else
constexpr char kVariant[] = "sumi";
#endif

fs::path Directory() {
  const fs::path profile = Utf8ToWide(SystemUtil::GetUserProfileDirectory());
  return profile.is_absolute() ? profile / L"diagnostics" : fs::path();
}

HRESULT CheckPath(const fs::path& path, bool directory, bool& exists) {
  exists = false;
  if (path.empty()) {
    return E_FAIL;
  }
  const DWORD attributes = ::GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    const DWORD error = ::GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
               ? S_OK
               : HRESULT_FROM_WIN32(error);
  }
  if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
      ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory) {
    return E_ACCESSDENIED;
  }
  exists = true;
  return S_OK;
}

bool CanWriteFromHost() {
  // The log belongs to a user-writable profile, never to a privileged host.
  static const bool unelevated = [] {
    wil::unique_handle token;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return ::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY,
                              token.put()) &&
           ::GetTokenInformation(token.get(), TokenElevation, &elevation,
                                 sizeof(elevation), &size) &&
           !elevation.TokenIsElevated;
  }();
  if (!unelevated) {
    return false;
  }
  wil::unique_handle thread_token;
  return !::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE,
                            thread_token.put()) &&
         ::GetLastError() == ERROR_NO_TOKEN;
}

// Serializes writers by denying write/delete sharing. A busy file is skipped,
// never waited on from an application's TSF thread. Check the opened handle
// rather than following a redirected file.
HRESULT Append(HANDLE file, const char* event, HRESULT status,
               uint32_t detail) {
  BY_HANDLE_FILE_INFORMATION info{};
  if (!::GetFileInformationByHandle(file, &info)) {
    return HRESULT_FROM_WIN32(::GetLastError());
  }
  if ((info.dwFileAttributes &
       (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
      info.nNumberOfLinks != 1) {
    return E_ACCESSDENIED;
  }
  SYSTEMTIME time{};
  ::GetSystemTime(&time);
  char line[192];
  const int length = std::snprintf(
      line, sizeof(line),
      "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu tid=%lu variant=%s "
      "event=%s hr=0x%08lX detail=%lu\r\n",
      unsigned(time.wYear), unsigned(time.wMonth), unsigned(time.wDay),
      unsigned(time.wHour), unsigned(time.wMinute), unsigned(time.wSecond),
      unsigned(time.wMilliseconds), ::GetCurrentProcessId(),
      ::GetCurrentThreadId(), kVariant, event,
      static_cast<unsigned long>(status), static_cast<unsigned long>(detail));
  if (length <= 0 || static_cast<size_t>(length) >= sizeof(line)) {
    return E_FAIL;
  }
  if (info.nFileSizeHigh != 0 ||
      static_cast<uint64_t>(info.nFileSizeLow) + length > kMaxLogBytes) {
    return S_FALSE;
  }
  DWORD written = 0;
  if (!::WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr)) {
    return HRESULT_FROM_WIN32(::GetLastError());
  }
  return written == static_cast<DWORD>(length) ? S_OK : E_FAIL;
}

const char* EventName(Event event) {
  switch (event) {
    case Event::kProfileStatus:
      return "tsf.profile";
    case Event::kTipActivation:
      return "tip.activation_requested";
    case Event::kBrandResource:
      return "tip.brand_resource";
    case Event::kLangBarManager:
      return "taskbar.manager";
    case Event::kLangBarInit:
      return "taskbar.init";
    case Event::kModeButtonInit:
      return "taskbar.mode_button_init";
    case Event::kModeButtonAdd:
      return "taskbar.mode_button_add";
    case Event::kModeSinkAttached:
      return "taskbar.mode_sink";
    case Event::kModeIcon:
      return "taskbar.mode_icon";
    case Event::kModeChanged:
      return "taskbar.mode_changed";
    case Event::kModeEnabled:
      return "taskbar.mode_enabled";
    case Event::kModeClick:
      return "taskbar.mode_click";
    case Event::kTsfConversionChanged:
      return "tsf.conversion_changed";
    case Event::kTsfOpenCloseChanged:
      return "tsf.open_close_changed";
  }
  return nullptr;
}

}  // namespace

HRESULT ReadState(State& state) noexcept {
  try {
    const fs::path dir = Directory();
    State next;
    bool exists;
    HRESULT hr = CheckPath(dir, /*directory=*/true, exists);
    if (FAILED(hr)) {
      return hr;
    }
    next.directory = dir.native();
    if (exists) {
      hr = CheckPath(dir / kActiveLog, /*directory=*/false, next.recording);
      if (FAILED(hr)) {
        return hr;
      }
      hr = CheckPath(dir / kCompletedLog, /*directory=*/false, next.has_log);
      if (FAILED(hr)) {
        return hr;
      }
      next.has_log |= next.recording;
    }
    state = std::move(next);
    return S_OK;
  } catch (...) {
    return E_FAIL;
  }
}

HRESULT SetRecording(bool recording) noexcept {
  try {
    State state;
    HRESULT hr = ReadState(state);
    if (FAILED(hr) || recording == state.recording) {
      return hr;
    }
    const fs::path dir = state.directory;
    const fs::path active = dir / kActiveLog;
    if (!recording) {
      // Renaming the active file both stops recording and preserves its data.
      return ::MoveFileExW(active.c_str(), (dir / kCompletedLog).c_str(),
                           MOVEFILE_REPLACE_EXISTING)
                 ? S_OK
                 : HRESULT_FROM_WIN32(::GetLastError());
    }
    if (!::CreateDirectoryW(dir.c_str(), nullptr)) {
      const DWORD error = ::GetLastError();
      if (error != ERROR_ALREADY_EXISTS) {
        return HRESULT_FROM_WIN32(error);
      }
    }
    bool directory_exists;
    hr = CheckPath(dir, /*directory=*/true, directory_exists);
    if (FAILED(hr) || !directory_exists) {
      return FAILED(hr) ? hr : E_FAIL;
    }
    const wil::unique_hfile file(::CreateFileW(
        active.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | DELETE,
        FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr));
    if (!file) {
      return HRESULT_FROM_WIN32(::GetLastError());
    }
    hr = Append(file.get(), "recording.started", S_OK, /*format version=*/1);
    if (hr != S_OK) {
      FILE_DISPOSITION_INFO remove{TRUE};
      ::SetFileInformationByHandle(file.get(), FileDispositionInfo, &remove,
                                   sizeof(remove));
      return FAILED(hr) ? hr : E_FAIL;
    }
    return S_OK;
  } catch (...) {
    return E_FAIL;
  }
}

void Record(Event event, HRESULT status, uint32_t detail) noexcept {
  const auto last_error =
      wil::scope_exit([error = ::GetLastError()] { ::SetLastError(error); });
  try {
    const char* const name = EventName(event);
    if (!name || !CanWriteFromHost()) {
      return;
    }
    const fs::path dir = Directory();
    bool exists;
    if (FAILED(CheckPath(dir, /*directory=*/true, exists)) || !exists) {
      return;
    }
    // OPEN_EXISTING is the opt-in check. After stopping, there is no active
    // file to open. Never create directories or files on a TSF event.
    const wil::unique_hfile file(::CreateFileW(
        (dir / kActiveLog).c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr));
    if (file) {
      (void)Append(file.get(), name, status, detail);
    }
  } catch (...) {
    // Diagnostics must not change the result of an IME or TSF operation.
  }
}

}  // namespace mozc::win32::sumi_diagnostics
