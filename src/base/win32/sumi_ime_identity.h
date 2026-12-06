// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef MOZC_BASE_WIN32_SUMI_IME_IDENTITY_H_
#define MOZC_BASE_WIN32_SUMI_IME_IDENTITY_H_

#include <guiddef.h>

namespace mozc::win32 {

#if defined(SUMI_MSIX_INPUT_TEST)
// {06310D09-F921-4C0B-BD01-90E520EF91E0}
inline constexpr GUID kSumiTextServiceGuid = {
    0x06310d09,
    0xf921,
    0x4c0b,
    {0xbd, 0x01, 0x90, 0xe5, 0x20, 0xef, 0x91, 0xe0}};
// {B99C54E5-16D1-4E6A-A4B3-D83B095CB60B}
inline constexpr GUID kSumiTextServiceProfile = {
    0xb99c54e5,
    0x16d1,
    0x4e6a,
    {0xa4, 0xb3, 0xd8, 0x3b, 0x09, 0x5c, 0xb6, 0x0b}};
#else
// {7A4A9B95-FF6B-4E40-BBF8-777C5035F8D0}
inline constexpr GUID kSumiTextServiceGuid = {
    0x7a4a9b95, 0xff6b, 0x4e40, {0xbb, 0xf8, 0x77, 0x7c, 0x50, 0x35, 0xf8, 0xd0}};
// {96FF0DA2-5038-4BBE-9530-A65CE80D074E}
inline constexpr GUID kSumiTextServiceProfile = {
    0x96ff0da2, 0x5038, 0x4bbe, {0x95, 0x30, 0xa6, 0x5c, 0xe8, 0x0d, 0x07, 0x4e}};
#endif

}  // namespace mozc::win32

#endif  // MOZC_BASE_WIN32_SUMI_IME_IDENTITY_H_
