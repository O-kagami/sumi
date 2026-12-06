// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/installer/sumi_preview_update.h"

#include <restartmanager.h>
#include <taskschd.h>
#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "absl/time/time.h"
#include "base/const.h"
#include "base/system_util.h"
#include "base/win32/wide_char.h"
#include "ipc/ipc.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"

namespace sumi::preview {
namespace fs = std::filesystem;
namespace {

constexpr wchar_t kLegacyGeneration[] = L"legacy";
constexpr wchar_t kRetiredKey[] = L"SOFTWARE\\Sumi\\RetiredPreviewReleases";
constexpr wchar_t kCleanupTask[] = L"Sumi IME Preview - Remove retired files";

bool IsVersion(std::wstring_view value) {
  for (const unsigned limit : {255u, 255u, 65535u}) {
    const auto separator = value.find(L'.');
    const auto part = value.substr(0, separator);
    if (part.empty() || part.size() > 5 ||
        (part.size() > 1 && part.front() == L'0')) {
      return false;
    }
    unsigned number = 0;
    for (const wchar_t digit : part) {
      if (digit < L'0' || digit > L'9') {
        return false;
      }
      number = number * 10 + (digit - L'0');
    }
    if (number > limit || (separator == value.npos) != (limit == 65535)) {
      return false;
    }
    if (separator != value.npos) {
      value.remove_prefix(separator + 1);
    }
  }
  return true;
}

bool IsBelow(std::wstring_view path, std::wstring_view directory) {
  return path.size() > directory.size() && path[directory.size()] == L'\\' &&
         SamePath(path.substr(0, directory.size()), directory);
}

TreeState GetFiles(const fs::path& directory, std::vector<fs::path>& files) {
  if (!IsPlainInstallPath(directory)) {
    return TreeState::kUnsafe;
  }
  if (::GetFileAttributesW(directory.c_str()) == INVALID_FILE_ATTRIBUTES) {
    return TreeState::kMissing;
  }
  std::error_code error;
  for (fs::recursive_directory_iterator it(directory, error), end;
       !error && it != end; it.increment(error)) {
    const DWORD attrs = ::GetFileAttributesW(it->path().c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
      return TreeState::kUnsafe;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
      files.push_back(it->path());
    }
  }
  return error ? TreeState::kUnsafe : TreeState::kIdle;
}

bool NoProcessUsesImages(const std::vector<fs::path>& files) {
  std::vector<LPCWSTR> images;
  for (const fs::path& file : files) {
    const auto extension = file.extension().native();
    if (SamePath(extension, L".dll") || SamePath(extension, L".exe")) {
      images.push_back(file.c_str());
    }
  }
  if (images.empty()) {
    return true;
  }
  wchar_t key[CCH_RM_SESSION_KEY + 1]{};
  DWORD session = 0;
  if (::RmStartSession(&session, 0, key) != ERROR_SUCCESS) {
    return false;
  }
  const auto end = wil::scope_exit([&] { ::RmEndSession(session); });
  // Only query Restart Manager; never call RmShutdown on an editor or shell.
  if (::RmRegisterResources(session, static_cast<UINT>(images.size()),
                            images.data(), 0, nullptr, 0, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  UINT needed = 0;
  UINT count = 0;
  DWORD reason = 0;
  return ::RmGetList(session, &needed, &count, nullptr, &reason) == ERROR_SUCCESS &&
         needed == 0 && count == 0 && reason == RmRebootReasonNone;
}

// Also detect non-image locks (such as an app-local XAML resource) before
// removing any file. Never schedule a MoveFileEx replacement/deletion at boot.
bool CanDeleteAllFiles(const std::vector<fs::path>& files) {
  for (const fs::path& file : files) {
    const wil::unique_hfile handle(::CreateFileW(
        file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle) {
      return false;
    }
  }
  return true;
}

bool PendingRenameMentionsSumi(const wchar_t* value_name,
                               const fs::path& program_files) {
  constexpr wchar_t kKey[] =
      L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
  DWORD bytes = 0;
  LONG result = ::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, value_name,
                               RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes);
  if (result == ERROR_FILE_NOT_FOUND) {
    return false;
  }
  if (result != ERROR_SUCCESS || bytes > 1024 * 1024) {
    return true;
  }
  std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 2, L'\0');
  result = ::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, value_name,
                          RRF_RT_REG_MULTI_SZ, nullptr, buffer.data(), &bytes);
  if (result != ERROR_SUCCESS) {
    return true;
  }
  const auto legacy = (program_files / kLegacyDirectory).native();
  const auto releases = (program_files / kReleaseDirectory).native();
  // Delete operations have an empty destination in the middle of this list.
  // Walk the actual byte count instead of stopping at the first empty string.
  for (size_t offset = 0; offset < bytes / sizeof(wchar_t);) {
    std::wstring_view name(buffer.data() + offset);
    offset += name.size() + 1;
    if (name.starts_with(L"!")) {
      name.remove_prefix(1);
    }
    if (name.starts_with(L"\\??\\")) {
      name.remove_prefix(4);
    }
    if (SamePath(name, legacy) || IsBelow(name, legacy) ||
        SamePath(name, releases) || IsBelow(name, releases)) {
      return true;
    }
  }
  return false;
}

using RetiredList = std::vector<std::wstring>;

bool ReadRetiredList(RetiredList& values) {
  wil::unique_hkey key;
  const LONG opened = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRetiredKey, 0,
                                      KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                                      key.put());
  if (opened != ERROR_SUCCESS) {
    return opened == ERROR_FILE_NOT_FOUND;
  }
  for (DWORD index = 0;; ++index) {
    wchar_t name[32]{};
    DWORD length = std::size(name);
    DWORD type = 0;
    const LONG result = ::RegEnumValueW(key.get(), index, name, &length, nullptr,
                                        &type, nullptr, nullptr);
    if (result == ERROR_NO_MORE_ITEMS) {
      return true;
    }
    if (result == ERROR_MORE_DATA) {
      continue;  // Not a generation written by this installer.
    }
    if (result != ERROR_SUCCESS) {
      return false;
    }
    if (type == REG_DWORD) {
      values.emplace_back(name, length);
    }
  }
}

HRESULT OpenTaskFolder(wil::com_ptr_nothrow<ITaskFolder>& folder) {
  wil::com_ptr_nothrow<ITaskService> service;
  HRESULT hr = ::CoCreateInstance(CLSID_TaskScheduler, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(service.put()));
  const VARIANT missing{};
  if (SUCCEEDED(hr)) {
    hr = service->Connect(missing, missing, missing, missing);
  }
  if (FAILED(hr)) {
    return hr;
  }
  const wil::unique_bstr root(::SysAllocString(L"\\"));
  return root ? service->GetFolder(root.get(), folder.put()) : E_OUTOFMEMORY;
}

std::wstring XmlText(std::wstring_view value) {
  std::wstring escaped;
  for (const wchar_t ch : value) {
    switch (ch) {
      case L'&':
        escaped += L"&amp;";
        break;
      case L'<':
        escaped += L"&lt;";
        break;
      case L'>':
        escaped += L"&gt;";
        break;
      default:
        escaped += ch;
        break;
    }
  }
  return escaped;
}

bool RequestRuntimeExit(std::string_view endpoint, const fs::path& executable,
                        std::string_view request) {
  mozc::IPCClient client(endpoint, mozc::win32::WideToUtf8(executable.native()));
  if (!client.Connected() ||
      client.GetServerProtocolVersion() != mozc::IPC_PROTOCOL_VERSION) {
    return false;
  }
  const wil::unique_handle process(
      ::OpenProcess(SYNCHRONIZE, FALSE, client.GetServerProcessId()));
  if (!process) {
    return false;
  }
  std::string response;
  // A converter can close its pipe instead of replying as it syncs and exits.
  client.Call(request, &response, absl::Seconds(2));
  return ::WaitForSingleObject(process.get(), 3000) == WAIT_OBJECT_0;
}

}  // namespace

bool SamePath(std::wstring_view first, std::wstring_view second) {
  if (first.size() != second.size()) {
    return false;
  }
  if (first.empty()) {
    return true;
  }
  const int length = static_cast<int>(first.size());
  return ::CompareStringOrdinal(first.data(), length, second.data(), length,
                                TRUE) == CSTR_EQUAL;
}

fs::path DirectoryOfGeneration(const fs::path& program_files,
                               std::wstring_view generation) {
  if (generation == kLegacyGeneration) {
    return program_files / kLegacyDirectory;
  }
  if (IsVersion(generation)) {
    return program_files / kReleaseDirectory / generation;
  }
  return {};
}

std::wstring GenerationOfTip(const fs::path& program_files,
                             const fs::path& tip) {
  if (SamePath(tip.native(), (program_files / kLegacyDirectory / kTipName).native())) {
    return kLegacyGeneration;
  }
  const auto version = tip.parent_path().filename().native();
  const fs::path directory = DirectoryOfGeneration(program_files, version);
  return IsVersion(version) && SamePath(tip.native(), (directory / kTipName).native())
             ? version
             : L"";
}

bool IsPlainInstallPath(const fs::path& directory) {
  if (!directory.is_absolute()) {
    return false;
  }
  for (fs::path path = directory; path != path.root_path(); path = path.parent_path()) {
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
      const DWORD error = ::GetLastError();
      if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
        return false;
      }
    } else if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
               (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
      return false;
    }
  }
  return true;
}

TreeState InspectRuntimeTree(const fs::path& directory) {
  std::vector<fs::path> files;
  const TreeState state = GetFiles(directory, files);
  if (state != TreeState::kIdle) {
    return state;
  }
  return NoProcessUsesImages(files) && CanDeleteAllFiles(files)
             ? TreeState::kIdle
             : TreeState::kBusy;
}

bool DeleteIdleRuntimeTree(const fs::path& directory) {
  const TreeState state = InspectRuntimeTree(directory);
  if (state == TreeState::kMissing) {
    return true;
  }
  if (state != TreeState::kIdle) {
    return false;
  }
  std::error_code error;
  fs::remove_all(directory, error);
  return !error;
}

bool HasPendingSumiFileOperation(const fs::path& program_files) {
  return PendingRenameMentionsSumi(L"PendingFileRenameOperations", program_files) ||
         PendingRenameMentionsSumi(L"PendingFileRenameOperations2", program_files);
}

bool QueueRetiredGeneration(std::wstring_view generation) {
  if (generation != kLegacyGeneration && !IsVersion(generation)) {
    return false;
  }
  wil::unique_hkey key;
  if (::RegCreateKeyExW(HKEY_LOCAL_MACHINE, kRetiredKey, 0, nullptr, 0,
                        KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, key.put(),
                        nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const DWORD retired = 1;
  return ::RegSetValueExW(key.get(), std::wstring(generation).c_str(), 0,
                          REG_DWORD, reinterpret_cast<const BYTE*>(&retired),
                          sizeof(retired)) == ERROR_SUCCESS;
}

bool SweepRetiredGenerations(const fs::path& program_files,
                             std::wstring_view active_generation) {
  RetiredList values;
  if (!ReadRetiredList(values) || HasPendingSumiFileOperation(program_files)) {
    return false;
  }
  bool finished = true;
  for (const auto& generation : values) {
    const auto directory = DirectoryOfGeneration(program_files, generation);
    if (directory.empty()) {
      continue;
    }
    // Never clean the current installation, even if a queued task is stale.
    if (generation != active_generation && !DeleteIdleRuntimeTree(directory)) {
      finished = false;
      continue;
    }
    const LONG erased = ::RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kRetiredKey,
                                              generation.c_str());
    finished &= erased == ERROR_SUCCESS || erased == ERROR_FILE_NOT_FOUND;
  }
  return finished;
}

bool HasBusyRetiredGeneration(const fs::path& program_files) {
  RetiredList values;
  if (!ReadRetiredList(values)) {
    return true;
  }
  return std::any_of(values.begin(), values.end(), [&](const auto& generation) {
    const auto directory = DirectoryOfGeneration(program_files, generation);
    if (directory.empty()) {
      return false;
    }
    const TreeState state = InspectRuntimeTree(directory);
    return state != TreeState::kIdle && state != TreeState::kMissing;
  });
}

HRESULT UpdateCleanupTask(const fs::path& active_registrar) {
  wil::com_ptr_nothrow<ITaskFolder> folder;
  const HRESULT hr = OpenTaskFolder(folder);
  if (FAILED(hr)) {
    return hr;
  }
  SYSTEMTIME now{};
  ::GetSystemTime(&now);
  wchar_t start[32]{};
  std::swprintf(start, std::size(start), L"%04u-%02u-%02uT%02u:%02u:%02uZ",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
  const std::wstring xml =
      L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
      L"<Triggers><TimeTrigger><Repetition><Interval>PT5M</Interval></Repetition>"
      L"<StartBoundary>" + std::wstring(start) +
      L"</StartBoundary></TimeTrigger></Triggers>"
      L"<Principals><Principal id=\"Sumi\"><UserId>S-1-5-18</UserId>"
      L"<RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
      L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
      L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
      L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
      L"<StartWhenAvailable>true</StartWhenAvailable><ExecutionTimeLimit>PT1M</ExecutionTimeLimit>"
      L"</Settings><Actions Context=\"Sumi\"><Exec><Command>" +
      XmlText(active_registrar.native()) +
      L"</Command><Arguments>--msi-sweep-retired</Arguments></Exec></Actions></Task>";
  const wil::unique_bstr name(::SysAllocString(kCleanupTask));
  const wil::unique_bstr body(::SysAllocString(xml.c_str()));
  const wil::unique_bstr system(::SysAllocString(L"S-1-5-18"));
  if (!name || !body || !system) {
    return E_OUTOFMEMORY;
  }
  VARIANT user{};
  user.vt = VT_BSTR;
  user.bstrVal = system.get();
  const VARIANT missing{};
  wil::com_ptr_nothrow<IRegisteredTask> task;
  return folder->RegisterTask(name.get(), body.get(), TASK_CREATE_OR_UPDATE,
                               user, missing, TASK_LOGON_SERVICE_ACCOUNT,
                               missing, task.put());
}

void DeleteCleanupTask() {
  wil::com_ptr_nothrow<ITaskFolder> folder;
  const wil::unique_bstr name(::SysAllocString(kCleanupTask));
  if (name && SUCCEEDED(OpenTaskFolder(folder))) {
    folder->DeleteTask(name.get(), 0);
  }
}

void RetireRuntimeForUser(const fs::path& old_directory) {
  mozc::commands::Input server;
  server.set_type(mozc::commands::Input::SHUTDOWN);
  RequestRuntimeExit("session", old_directory / mozc::kMozcServerName,
                      server.SerializeAsString());
  mozc::commands::RendererCommand renderer;
  renderer.set_type(mozc::commands::RendererCommand::SHUTDOWN);
  const auto renderer_path = old_directory / mozc::kMozcRenderer;
  const auto request = renderer.SerializeAsString();
  const std::string desktop = mozc::SystemUtil::GetDesktopNameAsString();
  const std::string endpoint = desktop.empty() ? "renderer" : "renderer." + desktop;
  if (RequestRuntimeExit(endpoint, renderer_path, request)) {
    return;
  }
  // An impersonated MSI process can run on a service desktop. Also try the
  // ordinary desktop in the installer's interactive Windows session. IPC
  // still verifies the same user's endpoint and the exact old executable.
  DWORD session = 0;
  if (!::ProcessIdToSessionId(::GetCurrentProcessId(), &session) || session == 0) {
    session = ::WTSGetActiveConsoleSessionId();
  }
  if (session != 0 && session != static_cast<DWORD>(-1)) {
    const auto interactive =
        "renderer." + std::to_string(session) + ".WinSta0.Default";
    if (interactive != endpoint) {
      RequestRuntimeExit(interactive, renderer_path, request);
    }
  }
}

}  // namespace sumi::preview
