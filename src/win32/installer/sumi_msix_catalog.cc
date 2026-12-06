// Sumi-specific code. See LICENSE-SUMI.md.
// Read-only MSIX payload audit. Never add catalogs to the system database.

#include <windows.h>

// The catalog SDK headers need the Win32 type declarations first.
#include <bcrypt.h>
#include <mscat.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace {

namespace fs = std::filesystem;

class File {
 public:
  explicit File(const fs::path& path)
      : handle_(::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
  ~File() {
    if (*this) {
      ::CloseHandle(handle_);
    }
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  explicit operator bool() const { return handle_ != INVALID_HANDLE_VALUE; }
  HANDLE get() const { return handle_; }

 private:
  const HANDLE handle_;
};

HRESULT LastError() {
  const DWORD code = ::GetLastError();
  return code == ERROR_SUCCESS ? E_FAIL : HRESULT_FROM_WIN32(code);
}

// Microsoft roots are checked by policy (not by matching a user-controlled
// certificate's subject string). The ordinary Authenticode check still has
// to succeed, including signature and chain validation.
HRESULT VerifyMicrosoftRoot(HANDLE state) {
  auto* provider = ::WTHelperProvDataFromStateData(state);
  if (!provider) {
    return TRUST_E_SUBJECT_NOT_TRUSTED;
  }
  const auto* signer = ::WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0);
  if (!signer || !signer->pChainContext) {
    return TRUST_E_SUBJECT_NOT_TRUSTED;
  }
  CERT_CHAIN_POLICY_PARA params{};
  params.cbSize = sizeof(params);
  CERT_CHAIN_POLICY_STATUS result{};
  result.cbSize = sizeof(result);
  if (!::CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_MICROSOFT_ROOT,
                                          signer->pChainContext, &params,
                                          &result)) {
    return LastError();
  }
  if (result.dwError == static_cast<DWORD>(CERT_E_UNTRUSTEDROOT)) {
    params.dwFlags =
        MICROSOFT_ROOT_CERT_CHAIN_POLICY_CHECK_APPLICATION_ROOT_FLAG;
    if (!::CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_MICROSOFT_ROOT,
                                            signer->pChainContext, &params,
                                            &result)) {
      return LastError();
    }
  }
  return static_cast<HRESULT>(result.dwError);
}

HRESULT CheckTrust(WINTRUST_DATA& data, bool microsoft) {
  GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  data.cbStruct = sizeof(data);
  data.dwUIChoice = WTD_UI_NONE;
  data.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
  data.dwProvFlags =
      WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
  data.dwStateAction = WTD_STATEACTION_VERIFY;
  HRESULT result = ::WinVerifyTrust(nullptr, &policy, &data);
  if (result == ERROR_SUCCESS && microsoft) {
    result = VerifyMicrosoftRoot(data.hWVTStateData);
  }
  data.dwStateAction = WTD_STATEACTION_CLOSE;
  ::WinVerifyTrust(nullptr, &policy, &data);
  return result;
}

HRESULT VerifyFile(const fs::path& path, HANDLE file, bool microsoft) {
  WINTRUST_FILE_INFO info{};
  info.cbStruct = sizeof(info);
  info.pcwszFilePath = path.c_str();
  info.hFile = file;
  WINTRUST_DATA data{};
  data.dwUnionChoice = WTD_CHOICE_FILE;
  data.pFile = &info;
  return CheckTrust(data, microsoft);
}

class CatalogAdmin {
 public:
  explicit CatalogAdmin(const wchar_t* algorithm) {
    if (!::CryptCATAdminAcquireContext2(&handle_, nullptr, algorithm, nullptr,
                                        0)) {
      result_ = LastError();
    }
  }
  ~CatalogAdmin() {
    if (handle_) {
      ::CryptCATAdminReleaseContext(handle_, 0);
    }
  }
  CatalogAdmin(const CatalogAdmin&) = delete;
  CatalogAdmin& operator=(const CatalogAdmin&) = delete;

  HRESULT Hash(HANDLE file) {
    if (result_ != S_OK) {
      return result_;
    }
    if (!::SetFilePointerEx(file, {}, nullptr, FILE_BEGIN)) {
      return LastError();
    }
    size_ = static_cast<DWORD>(hash_.size());
    if (!::CryptCATAdminCalcHashFromFileHandle2(handle_, file, &size_,
                                                hash_.data(), 0)) {
      return LastError();
    }
    if (size_ != 20 && size_ != 32) {
      return TRUST_E_BAD_DIGEST;
    }
    constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    tag_.clear();
    for (DWORD i = 0; i < size_; ++i) {
      tag_ += kHex[hash_[i] >> 4];
      tag_ += kHex[hash_[i] & 15];
    }
    return S_OK;
  }

  HRESULT Verify(const fs::path& catalog, const fs::path& path, HANDLE file,
                 bool microsoft) const {
    WINTRUST_CATALOG_INFO info{};
    info.cbStruct = sizeof(info);
    info.pcwszCatalogFilePath = catalog.c_str();
    info.pcwszMemberTag = tag_.c_str();
    info.pcwszMemberFilePath = path.c_str();
    info.hMemberFile = file;
    info.hCatAdmin = handle_;
    WINTRUST_DATA data{};
    data.dwUnionChoice = WTD_CHOICE_CATALOG;
    data.pCatalog = &info;
    return CheckTrust(data, microsoft);
  }

  HRESULT VerifySystemCatalog(const fs::path& path, HANDLE file) {
    const HRESULT hash = Hash(file);
    if (hash != S_OK) {
      return hash;
    }
    HRESULT result = TRUST_E_NOSIGNATURE;
    HCATINFO previous = nullptr;
    while (const HCATINFO entry = ::CryptCATAdminEnumCatalogFromHash(
               handle_, hash_.data(), size_, 0, &previous)) {
      CATALOG_INFO info{};
      info.cbStruct = sizeof(info);
      if (::CryptCATCatalogInfoFromContext(entry, &info, 0)) {
        result = Verify(info.wszCatalogFile, path, file, false);
        if (result == S_OK) {
          ::CryptCATAdminReleaseCatalogContext(handle_, entry, 0);
          return result;
        }
      }
      // Enumeration releases the previous context when advancing.
      previous = entry;
    }
    return result;
  }

 private:
  HCATADMIN handle_ = nullptr;
  HRESULT result_ = S_OK;
  std::array<BYTE, 32> hash_{};
  DWORD size_ = 0;
  std::wstring tag_;
};

bool IsPortableExecutable(const fs::path& path) {
  const File file(path);
  if (!file) {
    // Inspect all unreadable inputs instead of silently dropping a file.
    return true;
  }
  IMAGE_DOS_HEADER dos{};
  DWORD read = 0;
  if (!::ReadFile(file.get(), &dos, sizeof(dos), &read, nullptr)) {
    return true;
  }
  return read >= sizeof(dos.e_magic) && dos.e_magic == IMAGE_DOS_SIGNATURE;
}

bool HasExtension(std::wstring_view extension, const wchar_t* expected) {
  return ::CompareStringOrdinal(extension.data(),
                                static_cast<int>(extension.size()), expected,
                                -1, TRUE) == CSTR_EQUAL;
}

void Print(const char* kind, HRESULT value) {
  std::printf("%s=0x%08lX\n", kind, static_cast<unsigned long>(value));
}

// Explicit membership and default Windows trust are intentionally different.
// Do not use the supplied catalog when evaluating normal trust.
bool VerifyMember(const fs::path& catalog, const fs::path& path,
                  bool require_windows) {
  const File file(path);
  if (!file) {
    Print("OpenMember", LastError());
    return false;
  }
  BY_HANDLE_FILE_INFORMATION attributes{};
  if (!::GetFileInformationByHandle(file.get(), &attributes) ||
      (attributes.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
    Print("OpenMember", E_ACCESSDENIED);
    return false;
  }
  std::printf("File=%ls\n", path.filename().c_str());
  CatalogAdmin sha256(BCRYPT_SHA256_ALGORITHM);
  HRESULT member = sha256.Hash(file.get());
  if (member == S_OK) {
    member = sha256.Verify(catalog, path, file.get(), true);
  }
  Print("ExplicitMicrosoftCatalog", member);
  HRESULT ordinary = VerifyFile(path, file.get(), false);
  Print("AuthenticodeFile", ordinary);
  if (ordinary != S_OK) {
    ordinary = sha256.VerifySystemCatalog(path, file.get());
    if (ordinary != S_OK) {
      CatalogAdmin sha1(BCRYPT_SHA1_ALGORITHM);
      const HRESULT legacy = sha1.VerifySystemCatalog(path, file.get());
      if (ordinary == TRUST_E_NOSIGNATURE || legacy == S_OK) {
        ordinary = legacy;
      }
    }
  }
  Print("WindowsDefaultTrust", ordinary);
  return member == S_OK && (!require_windows || ordinary == S_OK);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc != 4 && argc != 5) {
    return 2;
  }
  const std::wstring_view mode(argv[1]);
  const bool require_windows =
      argc == 5 && std::wstring_view(argv[4]) == L"--require-windows-trust";
  if ((mode != L"--file" && mode != L"--tree") ||
      (argc == 5 && !require_windows)) {
    return 2;
  }
  const fs::path catalog(argv[2]);
  const fs::path input(argv[3]);
  if (!catalog.is_absolute() || !input.is_absolute()) {
    return 2;
  }
  const File file(catalog);
  const HRESULT trusted =
      file ? VerifyFile(catalog, file.get(), true) : LastError();
  Print("MicrosoftCatalogSignature", trusted);
  if (trusted != S_OK) {
    return 1;
  }
  if (mode == L"--file") {
    return VerifyMember(catalog, input, require_windows) ? 0 : 1;
  }
  bool all = true;
  size_t count = 0;
  std::error_code error;
  for (fs::recursive_directory_iterator it(input, error), end;
       !error && it != end; it.increment(error)) {
    const DWORD attributes = ::GetFileAttributesW(it->path().c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
      Print("InspectTree", E_ACCESSDENIED);
      return 1;
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
      continue;
    }
    const auto ext = it->path().extension().native();
    const bool executable_extension =
        HasExtension(ext, L".dll") || HasExtension(ext, L".exe");
    if (executable_extension || IsPortableExecutable(it->path())) {
      ++count;
      // Satellite resources and WinRT metadata are data, not code loaded
      // into host processes. Still require their signed catalog membership.
      const bool data =
          HasExtension(ext, L".mui") || HasExtension(ext, L".winmd");
      all = VerifyMember(catalog, it->path(), require_windows && !data) && all;
    }
  }
  std::printf("VerifiedPECount=%zu\n", count);
  return all && !error && count > 0 ? 0 : 1;
}
