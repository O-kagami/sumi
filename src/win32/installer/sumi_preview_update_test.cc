// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/installer/sumi_preview_update.h"

#include <wil/resource.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>

#include "base/file/temp_dir.h"
#include "base/win32/wide_char.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace sumi::preview {
namespace {

namespace fs = std::filesystem;

TEST(SumiPreviewUpdateTest, RecognizesOnlyOwnedCanonicalGenerationPaths) {
  const fs::path program_files(LR"(C:\Program Files)");
  EXPECT_EQ(GenerationOfTip(program_files, program_files / kLegacyDirectory /
                                               kTipName),
            L"legacy");
  const auto release_root = program_files / kReleaseDirectory;
  EXPECT_EQ(GenerationOfTip(program_files, release_root / L"1.0.3" / kTipName),
            L"1.0.3");
  EXPECT_TRUE(GenerationOfTip(program_files, release_root / L"1.0.03" / kTipName)
                  .empty());
  EXPECT_TRUE(GenerationOfTip(program_files, release_root / L"1.0.65536" / kTipName)
                  .empty());
  EXPECT_TRUE(GenerationOfTip(program_files, release_root / L".." / L"1.0.3" /
                                                kTipName)
                  .empty());
  EXPECT_TRUE(GenerationOfTip(program_files, program_files / L"Mozkey" / kTipName)
                  .empty());
  EXPECT_TRUE(DirectoryOfGeneration(program_files, L"..").empty());
  EXPECT_TRUE(DirectoryOfGeneration(program_files, L"legacy\\..").empty());
}

TEST(SumiPreviewUpdateTest, KeepsTheWholeRetiredTreeUntilItsFilesAreReleased) {
  const auto tmp = mozc::testing::MakeTempDirectoryOrDie();
  const fs::path root(mozc::win32::Utf8ToWide(tmp.path()));
  const auto previous = root / kReleaseDirectory / L"1.0.3";
  const auto current = root / kReleaseDirectory / L"1.0.4";
  ASSERT_TRUE(fs::create_directories(previous));
  ASSERT_TRUE(fs::create_directories(current));
  const auto blocked = previous / L"MainWindow.xbf";
  const auto sibling = previous / L"other-file";
  const auto active = current / L"new-file";
  for (const auto& file : {blocked, sibling, active}) {
    std::ofstream stream(file);
    stream << "test fixture\n";
    ASSERT_TRUE(stream);
  }
  {
    // An application can keep auxiliary files open without mapping an image.
    const wil::unique_hfile handle(::CreateFileW(
        blocked.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr));
    ASSERT_TRUE(handle);
    EXPECT_EQ(InspectRuntimeTree(previous), TreeState::kBusy);
    EXPECT_FALSE(DeleteIdleRuntimeTree(previous));
    EXPECT_TRUE(fs::exists(blocked));
    EXPECT_TRUE(fs::exists(sibling));
  }
  ASSERT_TRUE(DeleteIdleRuntimeTree(previous));
  EXPECT_EQ(InspectRuntimeTree(previous), TreeState::kMissing);
  EXPECT_TRUE(fs::exists(active));
}

TEST(SumiPreviewUpdateTest, DetectsAnImageStillLoadedByAnApplication) {
  const auto tmp = mozc::testing::MakeTempDirectoryOrDie();
  const fs::path root(mozc::win32::Utf8ToWide(tmp.path()));
  const auto previous = root / L"retired";
  ASSERT_TRUE(fs::create_directory(previous));
  wchar_t system[MAX_PATH]{};
  ASSERT_LT(0u, ::GetSystemDirectoryW(system, std::size(system)));
  const auto image = previous / L"sumi_mapped_image_fixture.dll";
  ASSERT_TRUE(fs::copy_file(fs::path(system) / L"version.dll", image));
  {
    const wil::unique_hmodule mapped(::LoadLibraryExW(
        image.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    ASSERT_TRUE(mapped);
    EXPECT_EQ(InspectRuntimeTree(previous), TreeState::kBusy);
    EXPECT_FALSE(DeleteIdleRuntimeTree(previous));
    EXPECT_TRUE(fs::exists(image));
  }
  EXPECT_TRUE(DeleteIdleRuntimeTree(previous));
}

}  // namespace
}  // namespace sumi::preview
