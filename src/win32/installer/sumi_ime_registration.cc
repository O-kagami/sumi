// Sumi-specific code. See LICENSE-SUMI.md.
#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <appmodel.h>
#include <msctf.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wil/com.h>
#include <wil/resource.h>

#include "base/win32/scoped_com.h"
#include "win32/base/input_dll.h"
#include "win32/base/tsf_profile.h"
#include "win32/base/tsf_registrar.h"
#include "win32/installer/sumi_preview_update.h"

#if !defined(SUMI_IME_PREVIEW) || !(defined(_M_ARM64) || defined(_M_X64))
#error The Sumi registrar must be built for 64-bit Windows with the Sumi identity.
#endif

namespace {

using mozc::win32::COMServerBitness;
using mozc::win32::TsfProfile;
using mozc::win32::TsfRegistrar;
namespace fs = std::filesystem;
using namespace sumi::preview;

std::wstring GuidString(REFGUID guid) {
  wchar_t value[39] = {};
  ::StringFromGUID2(guid, value, std::size(value));
  return value;
}

std::wstring InputTip() {
  return L"0411:" + GuidString(TsfProfile::GetTextServiceGuid()) +
         GuidString(TsfProfile::GetProfileGuid());
}

std::wstring ClassKey() {
  return L"SOFTWARE\\Classes\\CLSID\\" +
         GuidString(TsfProfile::GetTextServiceGuid());
}

bool KeyExists(HKEY hive, const std::wstring& path, REGSAM view) {
  HKEY key = nullptr;
  const LSTATUS result =
      ::RegOpenKeyExW(hive, path.c_str(), 0, KEY_READ | view, &key);
  if (result == ERROR_SUCCESS) {
    ::RegCloseKey(key);
  }
  return result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND;
}

bool ClassExists(HKEY hive, REGSAM view = KEY_WOW64_64KEY) {
  return KeyExists(hive, ClassKey(), view);
}

std::wstring InprocKey() { return ClassKey() + L"\\InProcServer32"; }

std::optional<std::wstring> ReadMachineString(
    const std::wstring& key, const wchar_t* name,
    DWORD view = RRF_SUBKEY_WOW6464KEY) {
  wchar_t value[2 * MAX_PATH]{};
  DWORD size = sizeof(value);
  if (::RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), name,
                     RRF_RT_REG_SZ | view, nullptr, value,
                     &size) != ERROR_SUCCESS) {
    return std::nullopt;
  }
  return value;
}

fs::path ProgramFiles() {
  wil::unique_cotaskmem_string program_files;
  const HRESULT hr = ::SHGetKnownFolderPath(FOLDERID_ProgramFiles,
                                          KF_FLAG_DONT_VERIFY, nullptr,
                                          program_files.put());
  return SUCCEEDED(hr) ? fs::path(program_files.get()) : fs::path();
}

std::wstring RegisteredTip() {
  return ReadMachineString(InprocKey(), nullptr).value_or(L"");
}

bool OwnsRegistration(const wchar_t* path) {
  return *path != L'\0' && SamePath(RegisteredTip(), path);
}

bool IsPlainFile(const fs::path& file) {
  const DWORD attrs = ::GetFileAttributesW(file.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

bool IsRelease(const fs::path& program_files, const fs::path& tip) {
  const auto generation = GenerationOfTip(program_files, tip);
  return !generation.empty() && generation != L"legacy" &&
         IsPlainInstallPath(tip.parent_path());
}

HRESULT CheckInstall(const fs::path& program_files, const fs::path& next,
                     const fs::path& previous) {
  if (!IsRelease(program_files, next) ||
      (!previous.empty() &&
       (GenerationOfTip(program_files, previous).empty() ||
        !IsPlainInstallPath(previous.parent_path()) || !IsPlainFile(previous))) ||
      SamePath(next.native(), previous.native())) {
    return E_INVALIDARG;
  }
  if (ClassExists(HKEY_CURRENT_USER) ||
      !SamePath(RegisteredTip(), previous.native()) ||
      (previous.empty() && ClassExists(HKEY_LOCAL_MACHINE))) {
    return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
  }
  if (HasPendingSumiFileOperation(program_files)) {
    return HRESULT_FROM_WIN32(ERROR_INSTALL_SUSPEND);
  }
  return S_OK;
}

HRESULT WriteMachineString(const std::wstring& key, const wchar_t* name,
                           const std::wstring& value) {
  return HRESULT_FROM_WIN32(::RegSetKeyValueW(
      HKEY_LOCAL_MACHINE, key.c_str(), name, REG_SZ, value.c_str(),
      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}

// Keep the profile itself and its per-user selection and enablement. Rebase
// only the two machine resource values written by TsfRegistrar.
HRESULT SwitchTipPaths(const fs::path& previous, const fs::path& next) {
  const std::wstring key = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" +
                           GuidString(TsfProfile::GetTextServiceGuid()) +
                           L"\\LanguageProfile\\0x00000411\\" +
                           GuidString(TsfProfile::GetProfileGuid());
  const auto icon = ReadMachineString(key, L"IconFile");
  const auto display = ReadMachineString(key, L"Display Description");
  if (!icon || !(SamePath(*icon, previous.native()) || SamePath(*icon, next.native()))) {
    return E_UNEXPECTED;
  }
  const auto suffix = L",-" + std::to_wstring(TsfProfile::GetDescriptionTextIndex());
  const auto old_display = L"@" + previous.native() + suffix;
  const auto new_display = L"@" + next.native() + suffix;
  if (display && !SamePath(*display, old_display) && !SamePath(*display, new_display)) {
    return E_UNEXPECTED;
  }
  HRESULT hr = WriteMachineString(key, L"IconFile", next.native());
  if (SUCCEEDED(hr) && display) {
    hr = WriteMachineString(key, L"Display Description", new_display);
  }
  if (SUCCEEDED(hr)) {
    // Change the loader path last, after the new payload and resources exist.
    hr = WriteMachineString(InprocKey(), nullptr, next.native());
  }
  if (FAILED(hr)) {
    WriteMachineString(key, L"IconFile", *icon);
    if (display) {
      WriteMachineString(key, L"Display Description", *display);
    }
  }
  return hr;
}

bool IsInteractiveUser() {
  // A managed install (e.g. SYSTEM with no logged-on user) must not try to
  // configure that service account's input methods.
  alignas(SID) BYTE sid[SECURITY_MAX_SID_SIZE];
  DWORD size = sizeof(sid);
  BOOL interactive = FALSE;
  return ::CreateWellKnownSid(WinInteractiveSid, nullptr, sid, &size) &&
         ::CheckTokenMembership(nullptr, sid, &interactive) && interactive;
}

int Report(const char* step, HRESULT result) {
  if (result == S_OK) {
    std::printf("%s=OK\n", step);
    return 0;
  }
  std::fprintf(stderr, "%s failed: 0x%08lX\n", step,
               static_cast<unsigned long>(result));
  return 1;
}

int ProbeDll(const wchar_t* path) {
  HMODULE dll = ::LoadLibraryExW(
      path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                         LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!dll) {
    return Report("LoadLibraryExW", HRESULT_FROM_WIN32(::GetLastError()));
  }
  using GetClassObject = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
  const auto get_class_object = reinterpret_cast<GetClassObject>(
      ::GetProcAddress(dll, "DllGetClassObject"));
  HRESULT hr = E_NOINTERFACE;
  if (get_class_object != nullptr) {
    wil::com_ptr_nothrow<IClassFactory> factory;
    hr = get_class_object(TsfProfile::GetTextServiceGuid(), IID_IClassFactory,
                          factory.put_void());
  }
  ::FreeLibrary(dll);
  return Report("SumiTIP", hr);
}

void RemoveRegistration(bool both_views = false) {
  TsfRegistrar::UnregisterCategories();
  TsfRegistrar::UnregisterProfiles();
  if (both_views) {
    TsfRegistrar::UnregisterCOMServer(COMServerBitness::k32bit);
  }
  TsfRegistrar::UnregisterCOMServer(COMServerBitness::k64bit);
}

std::wstring RegisteredTip32() {
  return ReadMachineString(InprocKey(), nullptr, RRF_SUBKEY_WOW6432KEY)
      .value_or(L"");
}

int Register(const wchar_t* path, const wchar_t* path32 = nullptr,
             const wchar_t* resource_path = nullptr) {
  const bool both_views = path32 != nullptr;
  if (ClassExists(HKEY_LOCAL_MACHINE) || ClassExists(HKEY_CURRENT_USER) ||
      (both_views && (ClassExists(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY) ||
                      ClassExists(HKEY_CURRENT_USER, KEY_WOW64_32KEY)))) {
    std::fputs("Refusing to overwrite a Sumi COM registration.\n", stderr);
    return 1;
  }
  HRESULT hr = TsfRegistrar::RegisterCOMServer(
      path, static_cast<DWORD>(std::wcslen(path)), COMServerBitness::k64bit);
  if (hr == S_OK && both_views) {
    hr = TsfRegistrar::RegisterCOMServer(
        path32, static_cast<DWORD>(std::wcslen(path32)),
        COMServerBitness::k32bit);
  }
  if (hr == S_OK) {
    hr = TsfRegistrar::RegisterProfiles(resource_path ? resource_path : path);
  }
  if (hr == S_OK) {
    hr = TsfRegistrar::RegisterCategories();
  }
  if (hr == S_OK && both_views) {
    // Enable the machine profile, without selecting a user's default IME.
    wil::com_ptr_nothrow<ITfInputProcessorProfiles> profiles;
    hr = ::CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(profiles.put()));
    if (SUCCEEDED(hr)) {
      hr = profiles->EnableLanguageProfileByDefault(
          TsfProfile::GetTextServiceGuid(), TsfProfile::GetLangId(),
          TsfProfile::GetProfileGuid(), TRUE);
    }
  }
  if (hr != S_OK || !OwnsRegistration(path) ||
      (both_views && !SamePath(RegisteredTip32(), path32))) {
    // The collision check above ensures only this installation's entries
    // are rolled back. Never use the Mozkey registration or uninstall code.
    RemoveRegistration(both_views);
    return Report("RegisterSumi", hr == S_OK ? E_FAIL : hr);
  }
  return Report("RegisterSumi", S_OK);
}

int Verify() {
  wil::com_ptr_nothrow<ITfTextInputProcessor> service;
  const HRESULT hr = ::CoCreateInstance(
      TsfProfile::GetTextServiceGuid(), nullptr, CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(service.put()));
  return Report("CreateSumiTIP", hr);
}

int SetUserTip(bool enabled) {
  const std::wstring tip = L"0x" + InputTip();
  if (!enabled) {
    return Report("DisableSumi", ::InstallLayoutOrTipUserReg(
                                    nullptr, nullptr, nullptr, tip.c_str(),
                                    ILOT_UNINSTALL) ? S_OK : E_FAIL);
  }
  if (Verify() != 0) {
    return 1;
  }
  // Enable only this profile; do not set the default or activate it.
  return Report("EnableSumi", ::InstallLayoutOrTip(tip.c_str(), 0) ? S_OK
                                                                  : E_FAIL);
}

// Consented local test of the external payload, not a Store install action.
#if defined(SUMI_MSIX_INPUT_TEST)
constexpr wchar_t kMsixDirectory[] = L"Sumi MSIX Elevation Lab";
#else
constexpr wchar_t kMsixDirectory[] = L"Sumi MSIX";
#endif
constexpr wchar_t kMsixReceipt[] = L".sumi-msix-payload";
constexpr wchar_t kTip32[] = L"sumi_tip32.dll";
#if defined(_M_ARM64)
constexpr USHORT kNativeMachine = IMAGE_FILE_MACHINE_ARM64;
constexpr wchar_t kMsixCom64[] = L"sumi_tip64x.dll";
constexpr wchar_t kMsixResource[] = L"sumi_tip64arm.dll";
#else
constexpr USHORT kNativeMachine = IMAGE_FILE_MACHINE_AMD64;
constexpr wchar_t kMsixCom64[] = L"sumi_tip64.dll";
constexpr wchar_t kMsixResource[] = L"sumi_tip64.dll";
#endif

bool ValidMsixVersion(std::wstring_view version) {
  for (int i = 0; i < 4; ++i) {
    const auto separator = version.find(L'.');
    const auto part = version.substr(0, separator);
    if (part.empty() || part.size() > 5 ||
        (part.front() == L'0' && (i == 0 || part.size() > 1)) ||
        ((separator == version.npos) != (i == 3))) {
      return false;
    }
    unsigned value = 0;
    for (const auto digit : part) {
      if (digit < L'0' || digit > L'9') {
        return false;
      }
      value = value * 10 + digit - L'0';
    }
    if (value > 65535) {
      return false;
    }
    if (i < 3) {
      version.remove_prefix(separator + 1);
    }
  }
  return true;
}

bool IsMsixRelease(const fs::path& directory) {
  const auto program_files = ProgramFiles();
  const auto version = directory.filename();
  return !program_files.empty() && ValidMsixVersion(version.native()) &&
         SamePath(directory.native(),
                  (program_files / kMsixDirectory / version).native()) &&
         IsPlainInstallPath(directory) &&
         IsPlainFile(directory / kMsixReceipt) &&
         IsPlainFile(directory / kRegistrarName) &&
         IsPlainFile(directory / kMsixCom64) &&
         IsPlainFile(directory / kMsixResource) &&
         IsPlainFile(directory / kTip32);
}

std::wstring TsfKey() {
  return L"SOFTWARE\\Microsoft\\CTF\\TIP\\" +
         GuidString(TsfProfile::GetTextServiceGuid());
}

std::wstring RegisteredMsixIcon() {
  return ReadMachineString(TsfKey() + L"\\LanguageProfile\\0x00000411\\" +
                               GuidString(TsfProfile::GetProfileGuid()),
                           L"IconFile")
      .value_or(L"");
}

bool MsixRegistrationAbsent() {
  return !ClassExists(HKEY_LOCAL_MACHINE) &&
         !ClassExists(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY) &&
         !KeyExists(HKEY_LOCAL_MACHINE, TsfKey(), KEY_WOW64_64KEY);
}

bool IsNativeMsixProcess() {
  USHORT process = 0;
  USHORT native = 0;
  return ::IsWow64Process2(::GetCurrentProcess(), &process, &native) &&
         process == IMAGE_FILE_MACHINE_UNKNOWN && native == kNativeMachine;
}

#if defined(SUMI_MSIX_INPUT_TEST)
constexpr wchar_t kLabPackageName[] = L"Sumi.MsixElevationLab";
constexpr wchar_t kLabPublisher[] = L"CN=Sumi MSIX Elevation Lab";
constexpr wchar_t kLabWindowTitle[] = L"Sumi MSIX 昇格実験";
constexpr wchar_t kLabInspect[] = L"--msix-lab-inspect";

// Windows must know this process as the app installed from the experiment's
// package. Never launch an elevated executable out of an unpacked layout.
LONG GetLabPackageRoot(fs::path& root) {
  UINT32 bytes = 0;
  LONG status =
      ::GetCurrentPackageInfo(PACKAGE_FILTER_HEAD, &bytes, nullptr, nullptr);
  if (status != ERROR_INSUFFICIENT_BUFFER) {
    return status == ERROR_SUCCESS ? ERROR_INVALID_DATA : status;
  }
  UINT32 count = 0;
  std::vector<BYTE> buffer(bytes);
  status = ::GetCurrentPackageInfo(PACKAGE_FILTER_HEAD, &bytes, buffer.data(),
                                   &count);
  if (status != ERROR_SUCCESS) {
    return status;
  }
  if (count != 1) {
    return ERROR_INVALID_DATA;
  }
  const auto& info = *reinterpret_cast<const PACKAGE_INFO*>(buffer.data());
  if ((info.flags & PACKAGE_PROPERTY_DEVELOPMENT_MODE) != 0 ||
      info.packageId.name == nullptr || info.packageId.publisher == nullptr ||
      std::wstring_view(info.packageId.name) != kLabPackageName ||
      std::wstring_view(info.packageId.publisher) != kLabPublisher ||
      info.path == nullptr || info.packageFullName == nullptr) {
    return ERROR_ACCESS_DENIED;
  }
  const auto program_files = ProgramFiles();
  const fs::path installed =
      program_files / L"WindowsApps" / info.packageFullName;
  if (program_files.empty() ||
      !SamePath(info.path, installed.native())) {
    return ERROR_ACCESS_DENIED;
  }
  wchar_t image[32768];
  const DWORD size =
      ::GetModuleFileNameW(nullptr, image, static_cast<DWORD>(std::size(image)));
  if (size == 0 || size >= std::size(image) ||
      !SamePath(std::wstring_view(image, size),
                (installed / kRegistrarName).native())) {
    return ERROR_ACCESS_DENIED;
  }
  root = installed;
  return ERROR_SUCCESS;
}

LONG OpenWithoutWriting(const wchar_t* path, REGSAM view) {
  HKEY key = nullptr;
  const LONG status = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0,
                                     KEY_CREATE_SUB_KEY | view, &key);
  if (status == ERROR_SUCCESS) {
    ::RegCloseKey(key);
  }
  return status;
}

int InspectLabToken() {
  if (!IsNativeMsixProcess()) {
    return ERROR_EXE_MACHINE_TYPE_MISMATCH;
  }
  HANDLE raw_token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &raw_token)) {
    return ::GetLastError();
  }
  const wil::unique_handle token(raw_token);
  TOKEN_ELEVATION elevation{};
  DWORD bytes = 0;
  if (!::GetTokenInformation(token.get(), TokenElevation, &elevation,
                             sizeof(elevation), &bytes)) {
    return ::GetLastError();
  }
  const LONG com64 =
      OpenWithoutWriting(L"SOFTWARE\\Classes\\CLSID", KEY_WOW64_64KEY);
  const LONG com32 =
      OpenWithoutWriting(L"SOFTWARE\\Classes\\CLSID", KEY_WOW64_32KEY);
  const LONG tsf =
      OpenWithoutWriting(L"SOFTWARE\\Microsoft\\CTF\\TIP", KEY_WOW64_64KEY);
  fs::path unused;
  const LONG package = GetLabPackageRoot(unused);
  std::printf("Package=%ld Elevated=%lu COM64=%ld COM32=%ld TSF=%ld\n",
              package, elevation.TokenIsElevated, com64, com32, tsf);
  if (!elevation.TokenIsElevated) {
    return ERROR_ACCESS_DENIED;
  }
  for (const LONG status : {com64, com32, tsf}) {
    if (status != ERROR_SUCCESS) {
      return status;
    }
  }
  // A successful access check is not a TSF registration test. Surface a
  // changed or lost package identity instead of attempting a different launch.
  return package;
}

int LaunchLabProbe() {
  if (!IsNativeMsixProcess()) {
    return Report("SumiMsixLabArchitecture",
                  HRESULT_FROM_WIN32(ERROR_EXE_MACHINE_TYPE_MISMATCH));
  }
  fs::path installed;
  const LONG status = GetLabPackageRoot(installed);
  if (status != ERROR_SUCCESS) {
    return Report("SumiMsixLabPackage", HRESULT_FROM_WIN32(status));
  }
  const auto active = fs::path(RegisteredTip()).parent_path();
  const bool already_registered =
      IsMsixRelease(active) &&
      SamePath(RegisteredTip32(), (active / kTip32).native()) &&
      SamePath(RegisteredMsixIcon(), (active / kMsixResource).native());
  const std::wstring registration =
      already_registered ? L"実験版 IME は登録済みです。\n\n"
                         : L"実験版 IME の登録は確認できませんでした。\n\n";
  if (::MessageBoxW(nullptr,
                    (registration +
                     L"管理者確認 (UAC) を表示し、IME の登録に必要な権限を"
                     L"読み取りだけで確認します。\n"
                     L"IME の登録、入力方式の切り替え、ファイルの配置は行いません。")
                        .c_str(),
                    kLabWindowTitle,
                    MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2) != IDYES) {
    return ERROR_CANCELLED;
  }
  const auto exe = installed / kRegistrarName;
  SHELLEXECUTEINFOW launch{};
  launch.cbSize = sizeof(launch);
  launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
  launch.lpVerb = L"runas";
  launch.lpFile = exe.c_str();
  launch.lpParameters = kLabInspect;
  launch.lpDirectory = installed.c_str();
  launch.nShow = SW_HIDE;
  DWORD code = ERROR_INVALID_HANDLE;
  if (!::ShellExecuteExW(&launch)) {
    code = ::GetLastError();
    if (code == ERROR_CANCELLED) {
      return code;
    }
  } else if (const wil::unique_handle process(launch.hProcess); process) {
    const DWORD wait = ::WaitForSingleObject(process.get(), 30000);
    if (wait == WAIT_TIMEOUT) {
      code = WAIT_TIMEOUT;
    } else if (wait != WAIT_OBJECT_0 ||
               !::GetExitCodeProcess(process.get(), &code)) {
      code = ::GetLastError();
    }
  }
  const auto message = code == ERROR_SUCCESS
                           ? std::wstring(L"昇格後もパッケージ ID があり、登録先を開けました。登録はしていません。")
                           : L"昇格または登録先のアクセス確認結果 (Win32): " +
                                 std::to_wstring(code) +
                                 L"\nIME の登録はしていません。";
  ::MessageBoxW(nullptr, message.c_str(), kLabWindowTitle,
                MB_OK | (code == ERROR_SUCCESS ? MB_ICONINFORMATION
                                              : MB_ICONWARNING));
  return code;
}
#endif  // SUMI_MSIX_INPUT_TEST

int HandleMsix(std::wstring_view command, int argc, wchar_t** argv) {
  BOOL admin = FALSE;
  alignas(SID) BYTE sid[SECURITY_MAX_SID_SIZE];
  DWORD bytes = sizeof(sid);
  UINT32 full_name_length = 0;
  if (!IsNativeMsixProcess() ||
      ::GetCurrentPackageFullName(&full_name_length, nullptr) !=
          APPMODEL_ERROR_NO_PACKAGE ||
      !::CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid,
                           &bytes) ||
      !::CheckTokenMembership(nullptr, sid, &admin) || !admin ||
#if !defined(SUMI_MSIX_INPUT_TEST)
      ReadMachineString(L"SOFTWARE\\Sumi\\Installer", L"ProductCode") ||
#endif
      ClassExists(HKEY_CURRENT_USER) ||
      ClassExists(HKEY_CURRENT_USER, KEY_WOW64_32KEY)) {
    return Report("ExternalSumiSetup", E_ACCESSDENIED);
  }
  const auto registered64 = RegisteredTip();
  const auto registered32 = RegisteredTip32();
  if (command == L"--msix-current" && argc == 2) {
    if (MsixRegistrationAbsent()) {
      std::puts("none");
      return 0;
    }
    const fs::path directory = fs::path(registered64).parent_path();
    if (!IsMsixRelease(directory) ||
        !SamePath(registered64, (directory / kMsixCom64).native()) ||
        !SamePath(registered32, (directory / kTip32).native()) ||
        !SamePath(RegisteredMsixIcon(), (directory / kMsixResource).native())) {
      return Report("ExistingSumiRegistration", E_ACCESSDENIED);
    }
    std::wprintf(L"%ls\n", directory.filename().c_str());
    return 0;
  }
  if (argc != 3) {
    return 2;
  }
  const fs::path directory = argv[2];
  if (!IsMsixRelease(directory)) {
    return Report("SumiMsixReleasePath", E_ACCESSDENIED);
  }
  const fs::path tip64 = directory / kMsixCom64;
  const fs::path tip32 = directory / kTip32;
  const fs::path resource = directory / kMsixResource;
  if (command == L"--msix-register") {
    if (!MsixRegistrationAbsent()) {
      return Report("ExistingSumiRegistration",
                    HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
    }
    return Register(tip64.c_str(), tip32.c_str(), resource.c_str());
  }
  const bool owns64 = SamePath(registered64, tip64.native());
  const bool owns32 = SamePath(registered32, tip32.native());
  const auto icon = RegisteredMsixIcon();
  const bool owns_profile = SamePath(icon, resource.native());
  if (command == L"--msix-unregister") {
    if (MsixRegistrationAbsent()) {
      return 0;
    }
    // Retry a partial removal, but never touch another installation's view.
    if (!(owns64 || owns32 || owns_profile) ||
        (!owns64 && ClassExists(HKEY_LOCAL_MACHINE)) ||
        (!owns32 && ClassExists(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY)) ||
        (!icon.empty() && !owns_profile)) {
      return Report("UnregisterSumiMsix", E_ACCESSDENIED);
    }
    RemoveRegistration(true);
    return Report("UnregisterSumiMsix",
                  MsixRegistrationAbsent() ? S_OK : E_FAIL);
  }
  if (command == L"--msix-delete-files") {
    if (owns64 || owns32 || owns_profile) {
      return Report("DeleteSumiMsix", E_ACCESSDENIED);
    }
    return Report("DeleteSumiMsix",
                  DeleteIdleRuntimeTree(directory)
                      ? S_OK
                      : HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION));
  }
  return 2;
}

void RemoveLegacySettingsLink(const fs::path& previous_directory) {
  wil::unique_cotaskmem_string programs;
  if (FAILED(::SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_DONT_VERIFY,
                                    nullptr, programs.put()))) {
    return;
  }
  const fs::path link = fs::path(programs.get()) / L"Sumi IME Settings.lnk";
  if (!IsPlainFile(link)) {
    return;
  }
  wil::com_ptr_nothrow<IShellLinkW> shell_link;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(shell_link.put())))) {
    return;
  }
  wil::com_ptr_nothrow<IPersistFile> file;
  wchar_t target[MAX_PATH]{};
  if (SUCCEEDED(shell_link.query_to(file.put())) &&
      SUCCEEDED(file->Load(link.c_str(), STGM_READ)) &&
      SUCCEEDED(shell_link->GetPath(target, std::size(target), nullptr, SLGP_RAWPATH)) &&
      SamePath(target, (previous_directory / L"SumiSettings.exe").native())) {
    // Delete only the shortcut created by the manual install script.
    file.reset();
    shell_link.reset();
    ::DeleteFileW(link.c_str());
  }
}

int HandleVersionedMsi(std::wstring_view command, int argc, wchar_t** argv) {
  const auto program_files = ProgramFiles();
  if (program_files.empty()) {
    return Report("SumiProgramFiles", E_FAIL);
  }
  if (argc == 2 && command == L"--msi-sweep-retired") {
    const fs::path current = RegisteredTip();
    if (!IsRelease(program_files, current) || !IsPlainFile(current)) {
      return Report("SweepSumiRetiredFiles", E_ACCESSDENIED);
    }
    if (SweepRetiredGenerations(program_files, GenerationOfTip(program_files, current))) {
      DeleteCleanupTask();
    }
    return 0;
  }
  if (argc < 3) {
    return 2;
  }
  const fs::path next = argv[2];
  if (!IsRelease(program_files, next) || ClassExists(HKEY_CURRENT_USER)) {
    return Report("SumiReleasePath", E_ACCESSDENIED);
  }
  if (argc == 3 && command == L"--msi-check-remove") {
    if (!OwnsRegistration(next.c_str())) {
      return Report("CheckSumiRemoval", E_ACCESSDENIED);
    }
    return Report("CheckSumiRetiredFiles",
                  HasBusyRetiredGeneration(program_files)
                      ? HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)
                      : S_OK);
  }
  if (argc == 3 && command == L"--msi-remove-current") {
    if (OwnsRegistration(next.c_str())) {
      RemoveRegistration();
    }
    return Report("UnregisterSumi", ClassExists(HKEY_LOCAL_MACHINE) ? E_FAIL : S_OK);
  }
  if (argc == 3 && command == L"--msi-restore-current") {
    return OwnsRegistration(next.c_str()) ? 0 : Register(next.c_str());
  }
  if (argc == 3 && command == L"--msi-finish-removal") {
    if (ClassExists(HKEY_LOCAL_MACHINE)) {
      return Report("FinishSumiRemoval", E_ACCESSDENIED);
    }
    DeleteCleanupTask();
    return Report("SweepSumiRetiredFiles",
                  SweepRetiredGenerations(program_files, L"") ? S_OK : E_FAIL);
  }
  if (argc != 4) {
    return 2;
  }
  const fs::path previous = argv[3];
  const auto older_generation = GenerationOfTip(program_files, previous);
  if (!previous.empty() && (older_generation.empty() ||
                             SamePath(previous.native(), next.native()) ||
                             !IsPlainInstallPath(previous.parent_path()))) {
    return Report("SumiPreviousReleasePath", E_ACCESSDENIED);
  }
  if (command == L"--msi-check") {
    const HRESULT hr = CheckInstall(program_files, next, previous);
    if (FAILED(hr)) {
      return Report("CheckSumiInstallTarget", hr);
    }
    // A released generation is immutable. Never install again over a path
    // that might have been left mapped by a failed or interrupted installation.
    return Report("CheckSumiInstallTarget",
                  ::GetFileAttributesW(next.parent_path().c_str()) == INVALID_FILE_ATTRIBUTES
                      ? S_OK
                      : HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
  }
  if (command == L"--msi-check-legacy-idle") {
    // A flat 1.0.0–1.0.2 *MSI* still deletes its files in its nested uninstall.
    // Allow the migration only once those files are idle. The manual flat
    // preview has no nested MSI and can remain loaded through the switch.
    constexpr wchar_t kInstallerKey[] = L"SOFTWARE\\Sumi\\Installer";
    if (older_generation == L"legacy" &&
        ReadMachineString(kInstallerKey, L"ProductCode").has_value() &&
        InspectRuntimeTree(previous.parent_path()) != TreeState::kIdle) {
      return Report("LegacySumiMsiFilesInUse",
                    HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION));
    }
    return 0;
  }
  if (command == L"--msi-activate") {
    const HRESULT hr = CheckInstall(program_files, next, previous);
    if (FAILED(hr) || !IsPlainFile(next) ||
        !IsPlainFile(next.parent_path() / kRegistrarName)) {
      return Report("ActivateSumiRelease", FAILED(hr) ? hr : E_ACCESSDENIED);
    }
    if (ProbeDll(next.c_str()) != 0) {
      return 1;
    }
    return previous.empty() ? Register(next.c_str())
                            : Report("SwitchSumiTip", SwitchTipPaths(previous, next));
  }
  if (command == L"--msi-rollback-activation") {
    if (!OwnsRegistration(next.c_str())) {
      return 0;
    }
    if (!previous.empty()) {
      return Report("RestoreSumiTip", SwitchTipPaths(next, previous));
    }
    RemoveRegistration();
    return Report("RollbackSumiTip", ClassExists(HKEY_LOCAL_MACHINE) ? E_FAIL : S_OK);
  }
  if (!OwnsRegistration(next.c_str()) || !IsPlainFile(next)) {
    return Report("ConfirmSumiActivation", E_ACCESSDENIED);
  }
  if (command == L"--msi-retire-runtime") {
    if (!previous.empty() && IsInteractiveUser()) {
      RetireRuntimeForUser(previous.parent_path());
      if (older_generation == L"legacy") {
        RemoveLegacySettingsLink(previous.parent_path());
      }
    }
    return 0;
  }
  if (command == L"--msi-retire-files") {
    if (!previous.empty() && !QueueRetiredGeneration(older_generation)) {
      return Report("QueueSumiRetirement", E_FAIL);
    }
    if (SweepRetiredGenerations(program_files, GenerationOfTip(program_files, next))) {
      DeleteCleanupTask();
      return 0;
    }
    const fs::path task_exe = next.parent_path() / kRegistrarName;
    return Report("RetrySumiRetirement",
                  IsPlainFile(task_exe) ? UpdateCleanupTask(task_exe) : E_ACCESSDENIED);
  }
  return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const std::wstring_view command = argc >= 2 ? argv[1] : L"";
  if (argc == 2 && command == L"--input-tip") {
    std::wprintf(L"%ls\n", InputTip().c_str());
    return 0;
  }
  mozc::ScopedCOMInitializer com;
  if (FAILED(com.error_code())) {
    return Report("CoInitialize", com.error_code());
  }

  if (argc == 3 && command == L"--probe") {
    return ProbeDll(argv[2]);
  }
#if defined(SUMI_MSIX_INPUT_TEST)
  if (argc == 1) {
    return LaunchLabProbe();
  }
  if (argc == 2 && command == kLabInspect) {
    return InspectLabToken();
  }
#endif
  if (command.starts_with(L"--msix-")) {
    return HandleMsix(command, argc, argv);
  }
#if !defined(SUMI_MSIX_INPUT_TEST)
  if (argc == 3 && command == L"--register") {
    return Register(argv[2]);
  }
  if (argc == 3 && command == L"--unregister" && OwnsRegistration(argv[2]) &&
      !ClassExists(HKEY_CURRENT_USER)) {
    RemoveRegistration();
    return Report("UnregisterSumi", ClassExists(HKEY_LOCAL_MACHINE) ? E_FAIL : S_OK);
  }
#endif
  if (argc == 2 && command == L"--verify") {
    return Verify();
  }
  if (argc == 2 && (command == L"--enable-user" || command == L"--disable-user")) {
    return SetUserTip(command == L"--enable-user");
  }
#if !defined(SUMI_MSIX_INPUT_TEST)
  if (argc == 2 &&
      (command == L"--msi-enable-user" || command == L"--msi-disable-user")) {
    return IsInteractiveUser() ? SetUserTip(command == L"--msi-enable-user") : 0;
  }
  if (command.starts_with(L"--msi-")) {
    return HandleVersionedMsi(command, argc, argv);
  }
#endif
  std::fputs("Unsupported command or Sumi registration path mismatch.\n", stderr);
  return 2;
}
