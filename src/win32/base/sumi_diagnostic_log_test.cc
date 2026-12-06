// Sumi-specific code. See LICENSE-SUMI.md.
#include "win32/base/sumi_diagnostic_log.h"

#include <windows.h>
#include <wil/resource.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc::win32::sumi_diagnostics {
namespace {

namespace fs = std::filesystem;

std::string ReadLog(const fs::path& log) {
  std::ifstream file(log, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

class SumiDiagnosticLogTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    ASSERT_EQ(ReadState(state_), S_OK);
    ASSERT_FALSE(state_.recording);
    ASSERT_FALSE(state_.has_log);
    directory_ = state_.directory;
    active_ = directory_ / L"taskbar-active.log";
    completed_ = directory_ / L"taskbar.log";
  }

  State state_;
  fs::path directory_;
  fs::path active_;
  fs::path completed_;
};

TEST_F(SumiDiagnosticLogTest, RecordingRequiresOptInAndStopsWithoutLosingLog) {
  wil::unique_handle token;
  ASSERT_TRUE(
      ::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, token.put()));
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  ASSERT_TRUE(::GetTokenInformation(token.get(), TokenElevation, &elevation,
                                    sizeof(elevation), &size));
  if (elevation.TokenIsElevated) {
    GTEST_SKIP() << "The diagnostic writer intentionally skips elevated hosts.";
  }

  Record(Event::kModeChanged, E_FAIL, 11);
  EXPECT_FALSE(fs::exists(directory_));
  ASSERT_EQ(SetRecording(true), S_OK);
  ASSERT_EQ(ReadState(state_), S_OK);
  EXPECT_TRUE(state_.recording);
  EXPECT_TRUE(state_.has_log);
  ::SetLastError(ERROR_BUSY);
  Record(Event::kModeChanged, E_FAIL, 11);
  EXPECT_EQ(::GetLastError(), ERROR_BUSY);

  const std::string captured = ReadLog(active_);
  EXPECT_NE(captured.find("event=recording.started hr=0x00000000 detail=1\r\n"),
            std::string::npos);
  EXPECT_NE(
      captured.find("event=taskbar.mode_changed hr=0x80004005 detail=11\r\n"),
      std::string::npos);
  ASSERT_EQ(SetRecording(true), S_OK);
  EXPECT_EQ(ReadLog(active_), captured);
  ASSERT_EQ(SetRecording(false), S_OK);
  ASSERT_EQ(ReadState(state_), S_OK);
  EXPECT_FALSE(state_.recording);
  EXPECT_TRUE(state_.has_log);
  Record(Event::kModeChanged, S_OK, 10);
  EXPECT_FALSE(fs::exists(active_));
  EXPECT_EQ(ReadLog(completed_), captured);

  ASSERT_EQ(SetRecording(true), S_OK);
  const std::string next = ReadLog(active_);
  EXPECT_EQ(next.find("event=taskbar.mode_changed"), std::string::npos);
  EXPECT_EQ(ReadLog(completed_), captured);
  ASSERT_EQ(SetRecording(false), S_OK);
  EXPECT_EQ(ReadLog(completed_), next);
}

TEST_F(SumiDiagnosticLogTest, InUseLogReportsStopFailureAndCanRetry) {
  ASSERT_EQ(SetRecording(true), S_OK);
  wil::unique_hfile reader(::CreateFileW(active_.c_str(), GENERIC_READ,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE,
                                         nullptr, OPEN_EXISTING, 0, nullptr));
  ASSERT_TRUE(reader);
  EXPECT_TRUE(FAILED(SetRecording(false)));
  ASSERT_EQ(ReadState(state_), S_OK);
  EXPECT_TRUE(state_.recording);
  EXPECT_FALSE(fs::exists(completed_));
  reader.reset();
  ASSERT_EQ(SetRecording(false), S_OK);
  EXPECT_FALSE(fs::exists(active_));
  EXPECT_TRUE(fs::exists(completed_));
}

TEST_F(SumiDiagnosticLogTest, SkipsWholeRecordRatherThanExceedingCapacity) {
  constexpr uintmax_t kNearCapacity = 256 * 1024 - 1;
  ASSERT_EQ(SetRecording(true), S_OK);
  fs::resize_file(active_, kNearCapacity);
  Record(Event::kModeIcon, S_OK, 10);
  EXPECT_EQ(fs::file_size(active_), kNearCapacity);
  ASSERT_EQ(SetRecording(false), S_OK);
  EXPECT_EQ(fs::file_size(completed_), kNearCapacity);
}

TEST_F(SumiDiagnosticLogTest, DoesNotAppendThroughHardLink) {
  ASSERT_EQ(SetRecording(true), S_OK);
  const fs::path other = directory_ / L"unrelated.log";
  ASSERT_TRUE(::CreateHardLinkW(other.c_str(), active_.c_str(), nullptr));
  const auto original = ReadLog(other);
  Record(Event::kModeIcon, S_OK, 10);
  EXPECT_EQ(ReadLog(other), original);
}

}  // namespace
}  // namespace mozc::win32::sumi_diagnostics
