// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "session/session_handler.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/flags/declare.h"
#include "absl/flags/flag.h"
#include "absl/log/check.h"
#include "absl/random/random.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/clock_mock.h"
#include "base/config_file_stream.h"
#include "base/file_util.h"
#include "base/port.h"
#include "config/config_handler.h"
#include "config/sumi_input_modes.h"
#include "data_manager/data_manager.h"
#include "data_manager/testing/mock_data_manager.h"
#include "engine/engine.h"
#include "engine/engine_interface.h"
#include "engine/engine_mock.h"
#include "engine/mock_data_engine_factory.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "protocol/engine_builder.pb.h"
#include "session/keymap.h"
#include "session/session_handler.h"
#include "session/session_handler_test_util.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"
#include "testing/test_peer.h"

ABSL_DECLARE_FLAG(int32_t, max_session_size);
ABSL_DECLARE_FLAG(int32_t, create_session_min_interval);
ABSL_DECLARE_FLAG(int32_t, last_command_timeout);
ABSL_DECLARE_FLAG(int32_t, last_create_session_timeout);

namespace mozc {

class EngineReloadAccessorTestPeer : public testing::TestPeer<SessionHandler> {
 public:
  explicit EngineReloadAccessorTestPeer(SessionHandler& handler)
      : testing::TestPeer<SessionHandler>(handler) {}

  PEER_METHOD(IsEngineReloadPathAllowed);
};

class KeyMapManagerAccessorTestPeer : public testing::TestPeer<SessionHandler> {
 public:
  explicit KeyMapManagerAccessorTestPeer(SessionHandler& handler)
      : testing::TestPeer<SessionHandler>(handler) {}

  PEER_VARIABLE(key_map_manager_);
  PEER_VARIABLE(session_map_);
};

namespace {

using ::mozc::session::testing::SessionHandlerTestBase;
using ::testing::Return;

EngineReloadResponse::Status SendMockEngineReloadRequest(
    SessionHandler& handler, const EngineReloadRequest& request) {
  commands::Command command;
  command.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  *command.mutable_input()->mutable_engine_reload_request() = request;
  handler.EvalCommand(&command);
  return command.output().engine_reload_response().status();
}

bool CreateSession(SessionHandler& handler, uint64_t* id) {
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
  command.mutable_input()->mutable_capability()->set_text_deletion(
      commands::Capability::DELETE_PRECEDING_TEXT);
  handler.EvalCommand(&command);
  if (id != nullptr) {
    *id = command.has_output() ? command.output().id() : 0;
  }
  return (command.output().error_code() == commands::Output::SESSION_SUCCESS);
}

bool DeleteSession(SessionHandler& handler, uint64_t id) {
  commands::Command command;
  command.mutable_input()->set_id(id);
  command.mutable_input()->set_type(commands::Input::DELETE_SESSION);
  return handler.EvalCommand(&command);
}

bool CleanUp(SessionHandler& handler, uint64_t id) {
  commands::Command command;
  command.mutable_input()->set_id(id);
  command.mutable_input()->set_type(commands::Input::CLEANUP);
  return handler.EvalCommand(&command);
}

bool IsGoodSession(SessionHandler& handler, uint64_t id) {
  commands::Command command;
  command.mutable_input()->set_id(id);
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::SPACE);
  handler.EvalCommand(&command);
  return (command.output().error_code() == commands::Output::SESSION_SUCCESS);
}

constexpr absl::string_view kMockMagicNumber = "MOCK";
constexpr absl::string_view kOssMagicNumber = "\xEFMOZC\x0D\x0A";
}  // namespace

class SessionHandlerTest : public SessionHandlerTestBase {
 protected:
  SessionHandlerTest() {
    const std::string mock_path =
        testing::GetSourcePath({"data_manager", "testing", "mock_mozc.data"});
    mock_request_.set_file_path(mock_path);
    mock_request_.set_magic_number(kMockMagicNumber);

    const std::string oss_path =
        testing::GetSourcePath({"data_manager", "oss", "mozc.data"});
    oss_request_.set_file_path(oss_path);
    oss_request_.set_magic_number(kOssMagicNumber);

    const std::string invalid_path =
        testing::GetSourcePath({"data_manager", "invalid", "mozc.data"});
    invalid_path_request_.set_file_path(invalid_path);
    invalid_path_request_.set_magic_number(kOssMagicNumber);

    invalid_data_request_.set_file_path(mock_path);
    invalid_data_request_.set_magic_number(kOssMagicNumber);

    mock_version_ = DataManager::CreateFromFile(mock_request_.file_path(),
                                                mock_request_.magic_number())
                        .value()
                        ->GetDataVersion();

    oss_version_ = DataManager::CreateFromFile(oss_request_.file_path(),
                                               oss_request_.magic_number())
                       .value()
                       ->GetDataVersion();
  }

  void SetUp() override {
    SessionHandlerTestBase::SetUp();
    Clock::SetClockForUnitTest(nullptr);

    std::unique_ptr<Engine> engine = Engine::CreateEngine();
    engine->SetAlwaysWaitForTesting(true);
    handler_ = std::make_unique<SessionHandler>(std::move(engine));
  }

  void TearDown() override {
    Clock::SetClockForUnitTest(nullptr);
    SessionHandlerTestBase::TearDown();
  }

  void ClearState() override {
    if (handler_) {
      commands::Command command;
      command.mutable_input()->set_type(commands::Input::CLEAR_USER_PREDICTION);
      handler_->EvalCommand(&command);
    }
    SessionHandlerTestBase::ClearState();
  }

  static std::unique_ptr<Engine> CreateMockDataEngine() {
    return MockDataEngineFactory::Create().value();
  }

  std::unique_ptr<SessionHandler> handler_;

  std::string mock_version_;
  std::string oss_version_;

  EngineReloadRequest mock_request_;
  EngineReloadRequest oss_request_;
  EngineReloadRequest invalid_path_request_;
  EngineReloadRequest invalid_data_request_;
};

TEST_F(SessionHandlerTest, MaxSessionSizeTest) {
  uint32_t expected_session_created_num = 0;
  const int32_t interval_time = 10;  // 10 sec
  absl::SetFlag(&FLAGS_create_session_min_interval, interval_time);
  ClockMock clock(absl::FromUnixSeconds(1000));
  Clock::SetClockForUnitTest(&clock);

  // The oldest item is removed
  const size_t session_size = 3;
  absl::SetFlag(&FLAGS_max_session_size, static_cast<int32_t>(session_size));
  {
    SessionHandler handler(CreateMockDataEngine());

    // Create session_size + 1 sessions
    std::vector<uint64_t> ids;
    for (size_t i = 0; i <= session_size; ++i) {
      uint64_t id = 0;
      EXPECT_TRUE(CreateSession(handler, &id));
      ++expected_session_created_num;
      ids.push_back(id);
      clock.Advance(absl::Seconds(interval_time));
    }

    for (int i = static_cast<int>(ids.size() - 1); i >= 0; --i) {
      if (i > 0) {  // this id is alive
        EXPECT_TRUE(IsGoodSession(handler, ids[i]));
      } else {  // the first id should be removed
        EXPECT_FALSE(IsGoodSession(handler, ids[i]));
      }
    }
  }

  absl::SetFlag(&FLAGS_max_session_size, static_cast<int32_t>(session_size));
  {
    SessionHandler handler(CreateMockDataEngine());

    // Create session_size sessions
    std::vector<uint64_t> ids;
    for (size_t i = 0; i < session_size; ++i) {
      uint64_t id = 0;
      EXPECT_TRUE(CreateSession(handler, &id));
      ++expected_session_created_num;
      ids.push_back(id);
      clock.Advance(absl::Seconds(interval_time));
    }

    absl::BitGen urbg;
    std::shuffle(ids.begin(), ids.end(), urbg);
    const uint64_t oldest_id = ids[0];
    for (size_t i = 0; i < session_size; ++i) {
      EXPECT_TRUE(IsGoodSession(handler, ids[i]));
    }

    // Create new session
    uint64_t id = 0;
    EXPECT_TRUE(CreateSession(handler, &id));
    ++expected_session_created_num;

    // the oldest id no longer exists
    EXPECT_FALSE(IsGoodSession(handler, oldest_id));
  }

  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, CreateSession_ConfigTest) {
  // Setting ATOK to ConfigHandler before all other initializations.
  //  Not using SET_CONFIG command
  // because we're emulating the behavior of initial launch of Mozc
  // decoder, where SET_CONFIG isn't sent.
  config::Config config;
  config.set_session_keymap(config::Config::ATOK);
  config::ConfigHandler::SetConfig(config);

  SessionHandler handler(CreateMockDataEngine());

  // The created session should be using ATOK keymap.
  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));
  {
    // Move to PRECOMPOSITION mode.
    // On Windows, its initial mode is DIRECT.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::ON);
    EXPECT_TRUE(handler.EvalCommand(&command));
  }
  {
    // Check if the config in ConfigHandler is respected
    // even without SET_CONFIG command.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::F7);
    input->mutable_key()->add_modifier_keys(commands::KeyEvent::CTRL);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().launch_tool_mode(),
              commands::Output::WORD_REGISTER_DIALOG);
  }
}

TEST_F(SessionHandlerTest, CreateSessionMinIntervalTest) {
  constexpr absl::Duration kIntervalTime = absl::Seconds(10);
  absl::SetFlag(&FLAGS_create_session_min_interval,
                absl::ToInt64Seconds(kIntervalTime));
  ClockMock clock(absl::FromUnixSeconds(1000));
  Clock::SetClockForUnitTest(&clock);

  SessionHandler handler(CreateMockDataEngine());

  uint64_t id = 0;
  EXPECT_TRUE(CreateSession(handler, &id));
  EXPECT_FALSE(CreateSession(handler, &id));

  clock.Advance(kIntervalTime - absl::Seconds(1));
  EXPECT_FALSE(CreateSession(handler, &id));

  clock.Advance(absl::Seconds(1));
  EXPECT_TRUE(CreateSession(handler, &id));

  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, CreateSessionNegativeIntervalTest) {
  absl::SetFlag(&FLAGS_create_session_min_interval, 0);
  ClockMock clock(absl::FromTimeT(1000));
  Clock::SetClockForUnitTest(&clock);

  SessionHandler handler(CreateMockDataEngine());

  uint64_t id = 0;
  EXPECT_TRUE(CreateSession(handler, &id));

  // A user can modify their system clock.
  clock.Advance(-absl::Seconds(1));
  EXPECT_TRUE(CreateSession(handler, &id));

  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, LastCreateSessionTimeoutTest) {
  constexpr absl::Duration kTimeout = absl::Seconds(10);
  absl::SetFlag(&FLAGS_last_create_session_timeout,
                absl::ToInt64Seconds(kTimeout));
  ClockMock clock(absl::FromUnixSeconds(1000));
  Clock::SetClockForUnitTest(&clock);

  SessionHandler handler(CreateMockDataEngine());

  uint64_t id = 0;
  EXPECT_TRUE(CreateSession(handler, &id));

  clock.Advance(kTimeout);
  EXPECT_TRUE(CleanUp(handler, id));

  // the session is removed by server
  EXPECT_FALSE(IsGoodSession(handler, id));

  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, LastCommandTimeoutTest) {
  const int32_t timeout = 10;  // 10 sec
  absl::SetFlag(&FLAGS_last_command_timeout, timeout);
  ClockMock clock(absl::FromUnixSeconds(1000));
  Clock::SetClockForUnitTest(&clock);

  SessionHandler handler(CreateMockDataEngine());

  uint64_t id = 0;
  EXPECT_TRUE(CreateSession(handler, &id));

  EXPECT_TRUE(CleanUp(handler, id));
  EXPECT_TRUE(IsGoodSession(handler, id));

  clock.Advance(absl::Seconds(timeout));
  EXPECT_TRUE(CleanUp(handler, id));
  EXPECT_FALSE(IsGoodSession(handler, id));

  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, ShutdownTest) {
  SessionHandler handler(CreateMockDataEngine());

  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));

  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SHUTDOWN);
    // EvalCommand returns false since the session no longer exists.
    EXPECT_FALSE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().id(), session_id);
  }

  {  // Any command should be rejected after shutdown.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::NO_OPERATION);
    EXPECT_FALSE(handler.EvalCommand(&command));
  }
}

TEST_F(SessionHandlerTest, ClearHistoryTest) {
  SessionHandler handler(CreateMockDataEngine());

  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));

  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::CLEAR_USER_HISTORY);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().id(), session_id);
  }

  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::CLEAR_USER_PREDICTION);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().id(), session_id);
  }

  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::CLEAR_UNUSED_USER_PREDICTION);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().id(), session_id);
  }
}

TEST_F(SessionHandlerTest, ElapsedTimeTest) {
  SessionHandler handler(CreateMockDataEngine());

  uint64_t id = 0;

  ClockMock clock(absl::FromUnixSeconds(1000));
  Clock::SetClockForUnitTest(&clock);
  EXPECT_TRUE(CreateSession(handler, &id));
  Clock::SetClockForUnitTest(nullptr);
}

TEST_F(SessionHandlerTest, ConfigTest) {
  config::Config config = config::ConfigHandler::GetCopiedConfig();
  SessionHandler handler(CreateMockDataEngine());

  {
    // Set KOTOERI keymap
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_type(commands::Input::SET_CONFIG);
    config.set_session_keymap(config::Config::KOTOERI);
    *input->mutable_config() = config;
    EXPECT_TRUE(handler.EvalCommand(&command));
    config = config::ConfigHandler::GetCopiedConfig();
    EXPECT_EQ(command.output().config().session_keymap(),
              config::Config::KOTOERI);
  }

  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));
  {
    // Move to PRECOMPOSITION mode.
    // On Windows, its initial mode is DIRECT.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::ON);
    EXPECT_TRUE(handler.EvalCommand(&command));
  }
  {
    // KOTOERI doesn't assign anything to ctrl+shift+space (precomposition) so
    // SEND_KEY shouldn't consume it.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::SPACE);
    input->mutable_key()->add_modifier_keys(commands::KeyEvent::SHIFT);
    input->mutable_key()->add_modifier_keys(commands::KeyEvent::CTRL);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_FALSE(command.output().consumed());
  }
  {
    // Set ATOK keymap
    // The existing Session should apply it immediately.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SET_CONFIG);
    config.set_session_keymap(config::Config::ATOK);
    *input->mutable_config() = config;
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().id(), command.input().id());
    config = config::ConfigHandler::GetCopiedConfig();
    EXPECT_EQ(command.output().config().session_keymap(), config::Config::ATOK);
  }
  {
    // ATOK assigns a function to ctrl+f7 (precomposition) (KOTOERI doesn't) so
    // TEST_SEND_KEY should consume it.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::F7);
    input->mutable_key()->add_modifier_keys(commands::KeyEvent::CTRL);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().launch_tool_mode(),
              commands::Output::WORD_REGISTER_DIALOG);
  }
}

TEST_F(SessionHandlerTest, SetConfigReportsStorageFailure) {
  SessionHandler handler(CreateMockDataEngine());
  const auto previous_config = config::ConfigHandler::GetSharedConfig();
  const std::string blocked_write =
      ConfigFileStream::GetFileName(
          config::ConfigHandler::GetConfigFileNameForTesting()) +
      ".tmp";
  ASSERT_OK(FileUtil::CreateDirectory(blocked_write));

  commands::Command command;
  command.mutable_input()->set_type(commands::Input::SET_CONFIG);
  config::Config* requested = command.mutable_input()->mutable_config();
  *requested = *previous_config;
  requested->set_use_live_conversion(!previous_config->use_live_conversion());

  // EvalCommand returns the server availability; the response carries the
  // command failure, without echoing an unsaved config as if it were active.
  EXPECT_TRUE(handler.EvalCommand(&command));
  EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_FAILURE);
  EXPECT_FALSE(command.output().has_config());
  EXPECT_EQ(config::ConfigHandler::GetSharedConfig(), previous_config);

  ASSERT_OK(FileUtil::RemoveDirectory(blocked_write));
  command.clear_output();
  EXPECT_TRUE(handler.EvalCommand(&command));
  EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_SUCCESS);
  ASSERT_TRUE(command.output().has_config());
  EXPECT_EQ(command.output().config().use_live_conversion(),
            requested->use_live_conversion());
}

TEST_F(SessionHandlerTest, PatchConfigDoesNotAdvanceRevisionOnWriteFailure) {
  SessionHandler handler(CreateMockDataEngine());
  uint64_t session_id = 0;
  ASSERT_TRUE(CreateSession(handler, &session_id));
  KeyMapManagerAccessorTestPeer peer(handler);
  const auto* slot = peer.session_map_()->MutableLookup(session_id);
  ASSERT_NE(slot, nullptr);
  ASSERT_NE(slot->get(), nullptr);
  const session::Session* const session = slot->get();

  commands::Command read;
  read.mutable_input()->set_type(commands::Input::GET_CONFIG);
  ASSERT_TRUE(handler.EvalCommand(&read));
  const uint64_t revision = read.output().config_revision();
  ASSERT_NE(revision, 0);

  commands::Command write;
  write.mutable_input()->set_type(commands::Input::PATCH_CONFIG);
  ASSERT_TRUE(handler.EvalCommand(&write));
  EXPECT_EQ(write.output().config_patch_status(),
            config::ConfigPatch::INVALID_PATCH);

  auto* patch = write.mutable_input()->mutable_config_patch();
  patch->set_expected_revision(revision);
  patch->set_use_live_conversion(!read.output().config().use_live_conversion());
  const std::string blocked_write =
      ConfigFileStream::GetFileName(
          config::ConfigHandler::GetConfigFileNameForTesting()) +
      ".tmp";
  ASSERT_OK(FileUtil::CreateDirectory(blocked_write));

  write.clear_output();
  ASSERT_TRUE(handler.EvalCommand(&write));
  EXPECT_EQ(write.output().config_patch_status(),
            config::ConfigPatch::WRITE_FAILED);
  EXPECT_EQ(write.output().config_revision(), revision);
  EXPECT_EQ(write.output().config().use_live_conversion(),
            read.output().config().use_live_conversion());
  EXPECT_EQ(session->context().GetConfig().use_live_conversion(),
            read.output().config().use_live_conversion());

  ASSERT_OK(FileUtil::RemoveDirectory(blocked_write));
  write.clear_output();
  ASSERT_TRUE(handler.EvalCommand(&write));
  EXPECT_EQ(write.output().config_patch_status(), config::ConfigPatch::SAVED);
  EXPECT_NE(write.output().config_revision(), revision);
  EXPECT_EQ(write.output().config().use_live_conversion(),
            patch->use_live_conversion());
  EXPECT_EQ(session->context().GetConfig().use_live_conversion(),
            patch->use_live_conversion());
}

TEST_F(SessionHandlerTest, UpdateComposition) {
  config::Config config = config::ConfigHandler::GetCopiedConfig();
  config::ConfigHandler::SetConfig(config);
  SessionHandler handler(CreateMockDataEngine());

  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));
  {
    // Move to PRECOMPOSITION mode.
    // On Windows, its initial mode is DIRECT.
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_KEY);
    input->mutable_key()->set_special_key(commands::KeyEvent::ON);
    EXPECT_TRUE(handler.EvalCommand(&command));
  }
  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SEND_COMMAND);
    input->mutable_command()->set_type(
        commands::SessionCommand::UPDATE_COMPOSITION);
    commands::SessionCommand::CompositionEvent* composition_event =
        input->mutable_command()->add_composition_events();
    composition_event->set_composition_string("かん字");
    composition_event->set_probability(1.0);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_TRUE(command.output().consumed());
    EXPECT_EQ(command.output().preedit().segment(0).value(), "かん字");
  }
}

#if defined(SUMI_IME_PREVIEW)
TEST_F(SessionHandlerTest, SumiInputWidthEditsApplyToAnExistingSession) {
  auto data = DataManager::CreateFromFile(oss_request_.file_path(),
                                          oss_request_.magic_number());
  ASSERT_OK(data.status());
  auto engine = Engine::CreateEngine(*std::move(data));
  ASSERT_OK(engine.status());
  SessionHandler handler(*std::move(engine));

  commands::Command setup;
  setup.mutable_input()->set_type(commands::Input::SET_CONFIG);
  auto* config = setup.mutable_input()->mutable_config();
  config->set_session_keymap(config::Config::MSIME);
  config->set_preedit_method(config::Config::ROMAN);
  config->set_punctuation_method(config::Config::TOUTEN_KUTEN);
  config->set_use_live_conversion(false);
  config->set_use_auto_conversion(false);
  config->set_use_direct_commit(false);
  config->set_history_learning_level(config::Config::NO_HISTORY);
  ASSERT_TRUE(handler.EvalCommand(&setup));
  ASSERT_EQ(setup.output().error_code(), commands::Output::SESSION_SUCCESS);

  uint64_t id = 0;
  ASSERT_TRUE(CreateSession(handler, &id));
  const auto eval = [&](commands::Input input) {
    input.set_id(id);
    commands::Command command;
    *command.mutable_input() = std::move(input);
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_SUCCESS);
    return std::move(*command.mutable_output());
  };
  const auto send_key = [&](commands::KeyEvent key) {
    commands::Input input;
    input.set_type(commands::Input::SEND_KEY);
    *input.mutable_key() = key;
    return eval(std::move(input));
  };
  const auto type = [&](absl::string_view text) {
    commands::Output output;
    for (const unsigned char ch : text) {
      commands::KeyEvent key;
      key.set_key_code(ch);
      output = send_key(key);
    }
    return output;
  };
  const auto press = [&](commands::KeyEvent::SpecialKey special) {
    commands::KeyEvent key;
    key.set_special_key(special);
    return send_key(key);
  };
  const auto preedit = [](const commands::Output& output) {
    std::string text;
    for (const auto& segment : output.preedit().segment()) {
      text += segment.value();
    }
    return text;
  };

  commands::Input on;
  on.set_type(commands::Input::SEND_COMMAND);
  auto* turn_on = on.mutable_command();
  turn_on->set_type(commands::SessionCommand::TURN_ON_IME);
  turn_on->set_composition_mode(commands::HIRAGANA);
  ASSERT_TRUE(eval(std::move(on)).status().activated());

  commands::Input get_config;
  get_config.set_type(commands::Input::GET_CONFIG);
  uint64_t revision = eval(get_config).config_revision();
  ASSERT_NE(revision, 0);
  const struct {
    bool digits;
    bool symbols;
    absl::string_view expected;
  } cases[] = {
      {false, false, "あ、。１２＋３４！"},
      {true, false, "あ、。12＋34！"},
      {false, true, "あ、。１２+３４!"},
      {true, true, "あ、。12+34!"},
      {false, false, "あ、。１２＋３４！"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.expected);
    commands::Input patch_config;
    patch_config.set_type(commands::Input::PATCH_CONFIG);
    auto* patch = patch_config.mutable_config_patch();
    patch->set_expected_revision(revision);
    auto* width = patch->mutable_sumi_settings_with_input_width();
    width->set_sumi_half_width_digits(c.digits);
    width->set_sumi_half_width_symbols(c.symbols);
    const auto saved = eval(std::move(patch_config));
    ASSERT_EQ(saved.config_patch_status(), config::ConfigPatch::SAVED);
    revision = saved.config_revision();

    EXPECT_EQ(preedit(type("a,.12+34!")), c.expected);
    EXPECT_EQ(press(commands::KeyEvent::ENTER).result().value(), c.expected);
    if (c.digits) {
      EXPECT_EQ(preedit(type("3.14")), "3.14");
      EXPECT_EQ(press(commands::KeyEvent::ENTER).result().value(), "3.14");
      EXPECT_EQ(preedit(type("123")), "123");
      const auto conversion = press(commands::KeyEvent::SPACE);
      EXPECT_EQ(preedit(conversion), "123");
      EXPECT_EQ(press(commands::KeyEvent::ENTER).result().value(), "123");

      EXPECT_EQ(preedit(type("123")), "123");
      EXPECT_EQ(preedit(press(commands::KeyEvent::F9)), "１２３");
      EXPECT_EQ(press(commands::KeyEvent::ENTER).result().value(), "１２３");

      EXPECT_EQ(preedit(type("123")), "123");
      const auto alternatives = press(commands::KeyEvent::SPACE);
      const auto& candidates = alternatives.all_candidate_words().candidates();
      const auto full_width = std::find_if(
          candidates.begin(), candidates.end(), [](const auto& candidate) {
            return candidate.value() == "１２３";
          });
      ASSERT_NE(full_width, candidates.end());
      commands::Input submit;
      submit.set_type(commands::Input::SEND_COMMAND);
      submit.mutable_command()->set_type(
          commands::SessionCommand::SUBMIT_CANDIDATE);
      submit.mutable_command()->set_id(full_width->id());
      EXPECT_EQ(eval(std::move(submit)).result().value(), "１２３");
    }
  }
  ASSERT_TRUE(DeleteSession(handler, id));
}

TEST_F(SessionHandlerTest, SumiLiveConversionDelayRespectsExplicitOverrides) {
  auto data = DataManager::CreateFromFile(oss_request_.file_path(),
                                          oss_request_.magic_number());
  ASSERT_OK(data.status());
  auto engine = Engine::CreateEngine(*std::move(data));
  ASSERT_OK(engine.status());
  SessionHandler handler(*std::move(engine));

  for (const int delay : {-1, 228, 0}) {
    SCOPED_TRACE(delay);
    commands::Command setup;
    auto* config = setup.mutable_input()->mutable_config();
    setup.mutable_input()->set_type(commands::Input::SET_CONFIG);
    config->set_use_live_conversion(true);
    config->set_preedit_method(config::Config::ROMAN);
    if (delay >= 0) {
      config->set_live_conversion_delay_msec(delay);
    }
    ASSERT_TRUE(handler.EvalCommand(&setup));
    ASSERT_EQ(setup.output().error_code(), commands::Output::SESSION_SUCCESS);

    uint64_t id = 0;
    ASSERT_TRUE(CreateSession(handler, &id));
    commands::Command command;
    command.mutable_input()->set_id(id);
    command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    command.mutable_input()->mutable_command()->set_type(
        commands::SessionCommand::TURN_ON_IME);
    command.mutable_input()->mutable_command()->set_composition_mode(
        commands::HIRAGANA);
    ASSERT_TRUE(handler.EvalCommand(&command));
    for (const char key : absl::string_view("nihon")) {
      command.Clear();
      command.mutable_input()->set_id(id);
      command.mutable_input()->set_type(commands::Input::SEND_KEY);
      command.mutable_input()->mutable_key()->set_key_code(key);
      ASSERT_TRUE(handler.EvalCommand(&command));
    }
    if (delay != 0) {
      ASSERT_TRUE(command.output().live_conversion_pending());
      ASSERT_TRUE(command.output().has_callback());
      EXPECT_EQ(command.output().callback().delay_millisec(),
                delay == -1 ? 100 : delay);
      const auto callback = command.output().callback().session_command();
      command.Clear();
      command.mutable_input()->set_id(id);
      command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
      *command.mutable_input()->mutable_command() = callback;
      ASSERT_TRUE(handler.EvalCommand(&command));
    }
    EXPECT_TRUE(command.output().live_conversion());
    EXPECT_FALSE(command.output().live_conversion_pending());
    EXPECT_TRUE(DeleteSession(handler, id));
  }
}

TEST_F(SessionHandlerTest, SumiPredictionStartsAtFourReadingCharacters) {
  auto data = DataManager::CreateFromFile(oss_request_.file_path(),
                                          oss_request_.magic_number());
  ASSERT_OK(data.status());
  auto engine = Engine::CreateEngine(*std::move(data));
  ASSERT_OK(engine.status());
  SessionHandler handler(*std::move(engine));

  // Ordinary composition, immediate live conversion, and delayed live
  // conversion must agree about the passive candidate list.
  for (const auto [live, delay] : {std::pair{false, 0u}, std::pair{true, 0u},
                                  std::pair{true, 200u}}) {
    SCOPED_TRACE(::testing::Message() << "live=" << live << " delay=" << delay);
    auto config = config::ConfigHandler::GetCopiedConfig();
    config.set_session_keymap(config::Config::MSIME);
    config.set_preedit_method(config::Config::ROMAN);
    config.set_use_dictionary_suggest(true);
    config.set_use_history_suggest(false);
    config.set_use_auto_conversion(false);
    config.set_use_live_conversion(live);
    config.set_live_conversion_delay_msec(delay);
    config.set_selection_shortcut(config::Config::SHORTCUT_123456789);
    config.set_show_candidate_window_on_initial_conversion(false);
    commands::Command setup;
    setup.mutable_input()->set_type(commands::Input::SET_CONFIG);
    *setup.mutable_input()->mutable_config() = config;
    ASSERT_TRUE(handler.EvalCommand(&setup));
    ASSERT_EQ(setup.output().error_code(), commands::Output::SESSION_SUCCESS);

    uint64_t id = 0;
    ASSERT_TRUE(CreateSession(handler, &id));
    const auto eval = [&](commands::Input input, bool allow_failure = false) {
      commands::Command command;
      input.set_id(id);
      *command.mutable_input() = std::move(input);
      EXPECT_TRUE(handler.EvalCommand(&command));
      if (!allow_failure) {
        EXPECT_EQ(command.output().error_code(),
                  commands::Output::SESSION_SUCCESS);
      }
      return std::move(*command.mutable_output());
    };
    const auto send = [&](commands::SessionCommand session_command,
                          bool allow_failure = false) {
      commands::Input input;
      input.set_type(commands::Input::SEND_COMMAND);
      *input.mutable_command() = std::move(session_command);
      return eval(std::move(input), allow_failure);
    };
    const auto type = [&](char ch) {
      commands::Input input;
      input.set_type(commands::Input::SEND_KEY);
      input.mutable_key()->set_key_code(ch);
      return eval(std::move(input));
    };
    const auto press = [&](commands::KeyEvent::SpecialKey key) {
      commands::Input input;
      input.set_type(commands::Input::SEND_KEY);
      input.mutable_key()->set_special_key(key);
      return eval(std::move(input));
    };

    commands::SessionCommand on;
    on.set_type(commands::SessionCommand::TURN_ON_IME);
    on.set_composition_mode(commands::HIRAGANA);
    ASSERT_TRUE(send(on).status().activated());

    commands::Output output;
    for (const char ch : absl::string_view("ohayo")) {
      output = type(ch);
      EXPECT_TRUE(output.has_preedit());
      EXPECT_FALSE(output.has_candidate_window());
    }
    if (delay != 0) {
      ASSERT_TRUE(output.live_conversion_pending());
      ASSERT_GT(output.preedit().segment_size(), 0);
      for (const auto& segment : output.preedit().segment()) {
        EXPECT_FALSE(segment.is_converted());
      }
      ASSERT_TRUE(output.has_callback());
      output = send(output.callback().session_command());
    }
    EXPECT_EQ(output.live_conversion(), live);
    EXPECT_FALSE(output.live_conversion_pending());
    EXPECT_FALSE(output.has_candidate_window());
    EXPECT_FALSE(output.preedit().is_manual_conversion());
    ASSERT_GT(output.preedit().segment_size(), 0);
    EXPECT_EQ(output.preedit().segment(0).is_converted(), live);
    EXPECT_EQ(output.preedit().segment(0).annotation(),
              live ? commands::Preedit::Segment::HIGHLIGHT
                   : commands::Preedit::Segment::UNDERLINE);

    // A pending k after おはよ does not count as a fourth kana.
    EXPECT_FALSE(type('k').has_candidate_window());
    EXPECT_FALSE(press(commands::KeyEvent::BACKSPACE).has_candidate_window());
    EXPECT_FALSE(press(commands::KeyEvent::TAB).has_candidate_window());

    output = type('u');  // おはよう
    ASSERT_TRUE(output.has_candidate_window());
    EXPECT_EQ(output.candidate_window().category(), commands::SUGGESTION);
    if (delay != 0) {
      ASSERT_TRUE(output.has_callback());
      output = send(output.callback().session_command());
    }
    ASSERT_TRUE(output.has_candidate_window());
    ASSERT_GT(output.candidate_window().candidate_size(), 0);
    const int old_id = output.candidate_window().candidate(0).id();

    output = press(commands::KeyEvent::BACKSPACE);
    EXPECT_TRUE(output.has_preedit());
    EXPECT_FALSE(output.has_candidate_window());
    commands::SessionCommand stale_click;
    stale_click.set_type(commands::SessionCommand::SUBMIT_CANDIDATE);
    stale_click.set_id(old_id);
    output = send(stale_click, /*allow_failure=*/true);
    EXPECT_FALSE(output.has_result());
    EXPECT_FALSE(output.has_candidate_window());

    output = press(commands::KeyEvent::SPACE);
    ASSERT_TRUE(output.has_candidate_window());
    EXPECT_EQ(output.candidate_window().category(), commands::CONVERSION);
    EXPECT_FALSE(output.live_conversion());
    EXPECT_TRUE(output.preedit().is_manual_conversion());
    ASSERT_GT(output.preedit().segment_size(), 0);
    EXPECT_TRUE(output.preedit().segment(0).is_converted());
    EXPECT_EQ(output.preedit().segment(0).annotation(),
              commands::Preedit::Segment::HIGHLIGHT);
    ASSERT_GE(output.candidate_window().candidate_size(), 2);
    const auto& second = output.candidate_window().candidate(1);
    EXPECT_EQ(second.annotation().shortcut(), "2");
    const int second_index = second.index();
    output = type('2');
    ASSERT_TRUE(output.candidate_window().has_focused_index());
    EXPECT_EQ(output.candidate_window().focused_index(), second_index);
    EXPECT_TRUE(output.preedit().is_manual_conversion());
    output = press(commands::KeyEvent::ENTER);
    EXPECT_TRUE(output.has_result());
    EXPECT_FALSE(output.has_preedit());
    ASSERT_TRUE(DeleteSession(handler, id));

    ASSERT_TRUE(CreateSession(handler, &id));
    ASSERT_TRUE(send(on).status().activated());
    for (const char ch : absl::string_view("ohayou")) {
      output = type(ch);
    }
    ASSERT_TRUE(output.has_candidate_window());
    ASSERT_EQ(output.candidate_window().category(), commands::SUGGESTION);
    output = press(commands::KeyEvent::TAB);
    ASSERT_TRUE(output.has_candidate_window());
    ASSERT_EQ(output.candidate_window().category(), commands::PREDICTION);
    EXPECT_FALSE(output.preedit().is_manual_conversion());
    ASSERT_GE(output.candidate_window().candidate_size(), 2);
    EXPECT_EQ(output.candidate_window().candidate(1).annotation().shortcut(),
              "2");
    const std::string predicted = output.candidate_window().candidate(1).value();
    output = type('2');
    ASSERT_TRUE(output.candidate_window().has_focused_index());
    EXPECT_EQ(output.candidate_window().focused_index(),
              output.candidate_window().candidate(1).index());
    output = press(commands::KeyEvent::ENTER);
    ASSERT_TRUE(output.has_result());
    EXPECT_EQ(output.result().value(), predicted);
    ASSERT_TRUE(DeleteSession(handler, id));

    // Also hit Space on pending live conversion, before delivering a timer.
    if (delay != 0) {
      ASSERT_TRUE(CreateSession(handler, &id));
      ASSERT_TRUE(send(on).status().activated());
      for (const char ch : absl::string_view("nihon")) {
        output = type(ch);
        EXPECT_FALSE(output.has_candidate_window());
      }
      ASSERT_TRUE(output.live_conversion_pending());
      output = press(commands::KeyEvent::SPACE);
      ASSERT_TRUE(output.has_candidate_window());
      EXPECT_EQ(output.candidate_window().category(), commands::CONVERSION);
      EXPECT_TRUE(output.preedit().is_manual_conversion());
      output = press(commands::KeyEvent::ESCAPE);
      ASSERT_TRUE(output.has_preedit());
      EXPECT_FALSE(output.preedit().is_manual_conversion());
      ASSERT_TRUE(DeleteSession(handler, id));
    }
  }
}

TEST_F(SessionHandlerTest, SumiCommaAndFullStopStayInPreeditUntilEnter) {
  auto data = DataManager::CreateFromFile(oss_request_.file_path(),
                                          oss_request_.magic_number());
  ASSERT_OK(data.status());
  auto engine = Engine::CreateEngine(*std::move(data));
  ASSERT_OK(engine.status());
  SessionHandler handler(*std::move(engine));

  for (const auto [live, delay] : {std::pair{false, 0u}, std::pair{true, 0u},
                                  std::pair{true, 200u}}) {
    auto config = config::ConfigHandler::GetCopiedConfig();
    config.set_session_keymap(config::Config::MSIME);
    config.set_preedit_method(config::Config::ROMAN);
    config.set_punctuation_method(config::Config::TOUTEN_KUTEN);
    config.set_use_auto_conversion(false);
    config.set_use_live_conversion(live);
    config.set_live_conversion_delay_msec(delay);
    // Existing Sumi profiles may have stored the legacy direct-commit keys.
    config.set_use_direct_commit(true);
    config.set_direct_commit_key(config::Config::DIRECT_COMMIT_KUTEN |
                                 config::Config::DIRECT_COMMIT_TOUTEN |
                                 config::Config::DIRECT_COMMIT_EXCLAMATION_MARK);
    commands::Command setup;
    setup.mutable_input()->set_type(commands::Input::SET_CONFIG);
    *setup.mutable_input()->mutable_config() = config;
    ASSERT_TRUE(handler.EvalCommand(&setup));
    ASSERT_EQ(setup.output().error_code(), commands::Output::SESSION_SUCCESS);

    for (const auto [key, punctuation] :
         {std::pair{'.', "。"}, std::pair{',', "、"}}) {
      SCOPED_TRACE(::testing::Message()
                   << "live=" << live << " delay=" << delay << " key=" << key);
      uint64_t id = 0;
      ASSERT_TRUE(CreateSession(handler, &id));
      const auto eval = [&](commands::Input input) {
        commands::Command command;
        input.set_id(id);
        *command.mutable_input() = std::move(input);
        EXPECT_TRUE(handler.EvalCommand(&command));
        EXPECT_EQ(command.output().error_code(),
                  commands::Output::SESSION_SUCCESS);
        return std::move(*command.mutable_output());
      };
      const auto type = [&](char ch) {
        commands::Input input;
        input.set_type(commands::Input::SEND_KEY);
        input.mutable_key()->set_key_code(ch);
        return eval(std::move(input));
      };
      const auto send = [&](const commands::SessionCommand& session_command) {
        commands::Input input;
        input.set_type(commands::Input::SEND_COMMAND);
        *input.mutable_command() = session_command;
        return eval(std::move(input));
      };

      commands::SessionCommand on;
      on.set_type(commands::SessionCommand::TURN_ON_IME);
      on.set_composition_mode(commands::HIRAGANA);
      ASSERT_TRUE(send(on).status().activated());
      for (const char ch : absl::string_view("nihon")) {
        EXPECT_TRUE(type(ch).has_preedit());
      }

      commands::Output output = type(key);
      ASSERT_FALSE(output.has_result());
      ASSERT_TRUE(output.has_preedit());
      auto visible_preedit = [](const commands::Output& output) {
        std::string value;
        for (const auto& segment : output.preedit().segment()) {
          value += segment.value();
        }
        return value;
      };
      EXPECT_TRUE(visible_preedit(output).ends_with(punctuation));
      if (delay != 0) {
        ASSERT_TRUE(output.live_conversion_pending());
        ASSERT_TRUE(output.has_callback());
        output = send(output.callback().session_command());
        EXPECT_FALSE(output.has_result());
        EXPECT_TRUE(output.live_conversion());
        EXPECT_TRUE(visible_preedit(output).ends_with(punctuation));
      }

      // Continuing to type extends the same composition, including the mark.
      output = type('a');
      ASSERT_FALSE(output.has_result());
      const std::string visible = visible_preedit(output);
      EXPECT_NE(visible.find(punctuation), std::string::npos);
      commands::Input enter;
      enter.set_type(commands::Input::SEND_KEY);
      enter.mutable_key()->set_special_key(commands::KeyEvent::ENTER);
      output = eval(std::move(enter));
      ASSERT_TRUE(output.has_result());
      EXPECT_EQ(output.result().value(), visible);
      EXPECT_FALSE(output.has_preedit());
      ASSERT_TRUE(DeleteSession(handler, id));
    }
  }
}

TEST_F(SessionHandlerTest, SumiDisablesModeSelectionWithoutDisablingImeOff) {
  SessionHandler handler(CreateMockDataEngine());
  uint64_t id = 0;
  ASSERT_TRUE(CreateSession(handler, &id));
  const auto send = [&](commands::SessionCommand::CommandType action,
                        commands::CompositionMode mode) {
    commands::Command command;
    auto* input = command.mutable_input();
    input->set_id(id);
    input->set_type(commands::Input::SEND_COMMAND);
    input->mutable_command()->set_type(action);
    if (mode != commands::DIRECT) {
      input->mutable_command()->set_composition_mode(mode);
    }
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_SUCCESS);
    return command.output().status();
  };

  using SessionCommand = commands::SessionCommand;
  for (const auto mode : {commands::HIRAGANA, commands::FULL_KATAKANA,
                          commands::HALF_KATAKANA, commands::HALF_ASCII,
                          commands::FULL_ASCII}) {
    SCOPED_TRACE(mode);
    const auto fallback = mode == commands::HIRAGANA ? commands::HALF_ASCII
                                                      : commands::HIRAGANA;
    commands::Command patch_command;
    auto* input = patch_command.mutable_input();
    input->set_type(commands::Input::PATCH_CONFIG);
    auto* patch = input->mutable_config_patch();
    patch->set_expected_revision(config::ConfigHandler::GetSnapshot().revision);
    patch->mutable_sumi_windows_settings()->set_sumi_enabled_input_modes(
        config::SumiInputModeBit(fallback));  // Direct menu entry is off, too.
    ASSERT_TRUE(handler.EvalCommand(&patch_command));
    ASSERT_EQ(patch_command.output().config_patch_status(),
              config::ConfigPatch::SAVED);
    EXPECT_EQ(send(SessionCommand::TURN_ON_IME, mode).mode(), fallback);
    send(SessionCommand::SWITCH_COMPOSITION_MODE, mode);
    auto status = send(SessionCommand::GET_STATUS, commands::DIRECT);
    EXPECT_TRUE(status.activated());
    EXPECT_EQ(status.mode(), fallback);
    EXPECT_FALSE(send(SessionCommand::TURN_OFF_IME, commands::DIRECT).activated());
  }
  EXPECT_TRUE(DeleteSession(handler, id));
}

TEST_F(SessionHandlerTest, SumiHalfAsciiWithoutConversionNeverStartsPreedit) {
  SessionHandler handler(CreateMockDataEngine());
  uint64_t id = 0;
  ASSERT_TRUE(CreateSession(handler, &id));
  const auto set_mode = [&](commands::SessionCommand::CommandType action) {
    commands::Command command;
    command.mutable_input()->set_id(id);
    command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    auto* mode = command.mutable_input()->mutable_command();
    mode->set_type(action);
    mode->set_composition_mode(commands::HALF_ASCII);
    EXPECT_TRUE(handler.EvalCommand(&command));
    return command.output();
  };
  const auto send_key = [&](const commands::KeyEvent& key) {
    commands::Command command;
    command.mutable_input()->set_id(id);
    command.mutable_input()->set_type(commands::Input::SEND_KEY);
    *command.mutable_input()->mutable_key() = key;
    EXPECT_TRUE(handler.EvalCommand(&command));
    return command.output();
  };
  const auto type = [&](unsigned char letter) {
    commands::KeyEvent key;
    key.set_key_code(letter);
    return send_key(key);
  };
  const auto expect_pass_through = [](const commands::Output& direct) {
    EXPECT_FALSE(direct.consumed());
    EXPECT_FALSE(direct.has_preedit());
    EXPECT_FALSE(direct.has_result());
    EXPECT_FALSE(direct.has_candidate_window());
  };

  using SessionCommand = commands::SessionCommand;
  EXPECT_EQ(set_mode(SessionCommand::TURN_ON_IME).status().mode(),
            commands::HALF_ASCII);
  const auto conversion = type('a');
  EXPECT_TRUE(conversion.consumed());
  ASSERT_TRUE(conversion.has_preedit());
  EXPECT_EQ(conversion.preedit().segment(0).value(), "a");

  // The menu leaf for 「変換なし」 uses the same TURN_OFF_IME command as the
  // TSF switcher, closing any old composition and leaving new keys to the app.
  const auto switch_off = set_mode(SessionCommand::TURN_OFF_IME);
  EXPECT_FALSE(switch_off.status().activated());
  EXPECT_FALSE(switch_off.has_preedit());
  ASSERT_TRUE(switch_off.has_result());
  EXPECT_EQ(switch_off.result().value(), "a");
  for (const unsigned char letter : {'a', '2', '.'}) {
    expect_pass_through(type(letter));
  }
  for (const auto special : {commands::KeyEvent::SPACE,
                             commands::KeyEvent::ENTER}) {
    commands::KeyEvent key;
    key.set_special_key(special);
    expect_pass_through(send_key(key));
  }
  EXPECT_TRUE(set_mode(SessionCommand::TURN_ON_IME).status().activated());
  EXPECT_TRUE(type('b').has_preedit());
  EXPECT_TRUE(DeleteSession(handler, id));
}
#endif  // SUMI_IME_PREVIEW

// Exercise the complete configuration lifecycle against an already-created
// Session.  The fixture isolates ConfigHandler storage in a temporary profile.
// Changing CUSTOM table content (without changing SessionKeymap::CUSTOM) must
// replace the manager owned by that same Session, including after RELOAD.
TEST_F(SessionHandlerTest, CustomLiveConversionTableUpdatesExistingSession) {
  SessionHandler handler(CreateMockDataEngine());
  uint64_t session_id = 0;
  ASSERT_TRUE(CreateSession(handler, &session_id));

  KeyMapManagerAccessorTestPeer peer(handler);
  auto* existing_session = peer.session_map_()->MutableLookup(session_id);
  ASSERT_NE(existing_session, nullptr);
  ASSERT_NE(existing_session->get(), nullptr);
  const session::Session* const original_session = existing_session->get();

  const auto make_custom_config = [](const std::string& live_action) {
    config::Config config = config::ConfigHandler::GetCopiedConfig();
    config.set_session_keymap(config::Config::CUSTOM);
    config.set_use_live_conversion(true);
    config.set_custom_keymap_table(
        "status\tkey\tcommand\n"
        "Conversion\tSpace\tConvertNext\n"
        "LiveConversion\tSpace\t" + live_action + "\n"
        "ZenzConversion\tSpace\tRevertZenzToMozc\n");
    return config;
  };

  const auto send_config = [&](const config::Config& config) {
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::SET_CONFIG);
    *command.mutable_input()->mutable_config() = config;
    ASSERT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().error_code(),
              commands::Output::SESSION_SUCCESS);
  };

  commands::KeyEvent space;
  space.set_special_key(commands::KeyEvent::SPACE);
  const auto verify_existing_session = [&](const std::string& live_action) {
    auto* slot = peer.session_map_()->MutableLookup(session_id);
    ASSERT_NE(slot, nullptr);
    ASSERT_NE(slot->get(), nullptr);
    EXPECT_EQ(slot->get(), original_session);

    const keymap::KeyMapManager& active =
        (*slot)->context().GetKeyMapManager();
    EXPECT_EQ(&active, peer.key_map_manager_().get());
    EXPECT_EQ((*slot)->context().GetConfig().session_keymap(),
              config::Config::CUSTOM);

    keymap::CommandSequence sequence;
    ASSERT_TRUE(active.GetCommandSequenceConversion(space, &sequence));
    EXPECT_EQ(sequence, (keymap::CommandSequence{"ConvertNext"}));
    ASSERT_TRUE(active.GetCommandSequenceLiveConversion(space, &sequence));
    EXPECT_EQ(sequence, (keymap::CommandSequence{live_action}));
    bool specialized_override = false;
    ASSERT_TRUE(active.GetCommandSequenceZenzLiveConversion(
        space, &sequence, &specialized_override));
    EXPECT_TRUE(specialized_override);
    EXPECT_EQ(sequence, (keymap::CommandSequence{"RevertZenzToMozc"}));
  };

  // GUI-equivalent IPC SET_CONFIG of the first CUSTOM table.
  send_config(make_custom_config("Commit"));
  const std::shared_ptr<keymap::KeyMapManager> first_manager =
      peer.key_map_manager_();
  verify_existing_session("Commit");

  // Changing only the table must rebuild the manager and update the existing
  // Session; do not rely on the enum changing from CUSTOM to another keymap.
  send_config(make_custom_config("Cancel"));
  const std::shared_ptr<keymap::KeyMapManager> second_manager =
      peer.key_map_manager_();
  EXPECT_NE(first_manager.get(), second_manager.get());
  verify_existing_session("Cancel");

  // Re-sending exactly the current config should not rebuild the manager.
  send_config(config::ConfigHandler::GetCopiedConfig());
  EXPECT_EQ(peer.key_map_manager_().get(), second_manager.get());
  verify_existing_session("Cancel");

  // A config change made outside of this handler must be seen on RELOAD and
  // propagated to the same Session, without creating a new Session object.
  config::ConfigHandler::SetConfig(make_custom_config("Commit"));
  commands::Command reload;
  reload.mutable_input()->set_type(commands::Input::RELOAD);
  ASSERT_TRUE(handler.EvalCommand(&reload));
  EXPECT_EQ(reload.output().error_code(),
            commands::Output::SESSION_SUCCESS);
  EXPECT_NE(peer.key_map_manager_().get(), second_manager.get());
  verify_existing_session("Commit");
}

TEST_F(SessionHandlerTest, KeyMapTest) {
  const keymap::KeyMapManager* msime_keymap;

  SessionHandler handler(CreateMockDataEngine());

  uint64_t session_id = 0;
  EXPECT_TRUE(CreateSession(handler, &session_id));

  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SET_CONFIG);
    input->mutable_config()->set_session_keymap(config::Config::MSIME);
    EXPECT_TRUE(handler.EvalCommand(&command));
    msime_keymap =
        KeyMapManagerAccessorTestPeer(handler).key_map_manager_().get();
  }
  {
    commands::Command command;
    commands::Input* input = command.mutable_input();
    input->set_id(session_id);
    input->set_type(commands::Input::SET_CONFIG);
    input->mutable_config()->set_session_keymap(config::Config::KOTOERI);
    EXPECT_TRUE(handler.EvalCommand(&command));
    // As different keymap is set, the handler's keymap manager should be
    // updated.
    EXPECT_NE(KeyMapManagerAccessorTestPeer(handler).key_map_manager_().get(),
              msime_keymap);
  }
}

TEST_F(SessionHandlerTest, VerifySyncIsCalledTest) {
  // Tests if sync is called for the following input commands.
  commands::Input::CommandType command_types[] = {
      commands::Input::DELETE_SESSION,
      commands::Input::CLEANUP,
  };
  for (size_t i = 0; i < std::size(command_types); ++i) {
    auto engine = std::make_unique<MockEngine>();
    EXPECT_CALL(*engine, Sync()).WillOnce(Return(true));

    // Set up a session handler and a input command.
    SessionHandler handler(std::move(engine));
    commands::Command command;
    command.mutable_input()->set_id(0);
    command.mutable_input()->set_type(command_types[i]);

    handler.EvalCommand(&command);
  }
}

TEST_F(SessionHandlerTest, SyncDataTest) {
  auto engine = std::make_unique<MockEngine>();
  EXPECT_CALL(*engine, Sync()).WillOnce(Return(true));
  EXPECT_CALL(*engine, Wait()).WillOnce(Return(true));

  // Set up a session handler and a input command.
  SessionHandler handler(std::move(engine));
  commands::Command command;
  command.mutable_input()->set_id(0);
  command.mutable_input()->set_type(commands::Input::SYNC_DATA);

  handler.EvalCommand(&command);
}

// Tests the interaction with DataLoader for successful Engine reload event.
TEST_F(SessionHandlerTest, EngineReloadSuccessfulScenarioTest) {
  handler_->SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, mock_request_),
            EngineReloadResponse::ACCEPTED);

  // A new engine should be built on create session event because the session
  // handler currently holds no session.
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
  handler_->EvalCommand(&command);
  EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_SUCCESS);
  EXPECT_TRUE(command.output().has_engine_reload_response());
  EXPECT_EQ(command.output().engine_reload_response().status(),
            EngineReloadResponse::RELOADED);
  EXPECT_NE(command.output().id(), 0);

  // When the engine is created first, we wait until the engine gets ready.
  EXPECT_EQ(handler_->GetDataVersion(), mock_version_);

  // New session is created, but Build is not called as the id is the same.
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, mock_request_),
            EngineReloadResponse::ACCEPTED);

  uint64_t id = 0;
  ASSERT_TRUE(DeleteSession(*handler_, id));
  ASSERT_TRUE(CreateSession(*handler_, &id));
  EXPECT_EQ(handler_->GetDataVersion(), mock_version_);
}

// Tests situations to handle multiple new requests.
TEST_F(SessionHandlerTest, EngineUpdateSuccessfulScenarioTest) {
  handler_->SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  // engine_id = 1
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, mock_request_),
            EngineReloadResponse::ACCEPTED);

  // build request is called one per new engine reload request.
  uint64_t id = 0;
  ASSERT_TRUE(CreateSession(*handler_, &id));
  EXPECT_EQ(handler_->GetDataVersion(), mock_version_);

  // engine_id = 2
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, oss_request_),
            EngineReloadResponse::ACCEPTED);

  ASSERT_TRUE(DeleteSession(*handler_, id));
  ASSERT_TRUE(CreateSession(*handler_, &id));
  EXPECT_EQ(handler_->GetDataVersion(), oss_version_);
}

// Tests the interaction with DataLoader in the situation where requested data
// is broken.
TEST_F(SessionHandlerTest, EngineReloadInvalidDataTest) {
  handler_->SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  const absl::string_view initial_version = handler_->GetDataVersion();

  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, invalid_path_request_),
            EngineReloadResponse::ACCEPTED);

  // Build() is called, but it returns invalid data, so new data is not used.
  EXPECT_EQ(handler_->GetDataVersion(), initial_version);

  // CreateSession does not contain engine_reload_response.
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
  handler_->EvalCommand(&command);
  EXPECT_EQ(command.output().error_code(), commands::Output::SESSION_SUCCESS);
  EXPECT_FALSE(command.output().has_engine_reload_response());
  EXPECT_NE(command.output().id(), 0);

  EXPECT_EQ(handler_->GetDataVersion(), initial_version);

  // Sends the same request again, but the request is already marked as
  // unregistered.
  uint64_t id = 0;
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, invalid_path_request_),
            EngineReloadResponse::ACCEPTED);
  ASSERT_TRUE(DeleteSession(*handler_, id));
  ASSERT_TRUE(CreateSession(*handler_, &id));
  EXPECT_EQ(handler_->GetDataVersion(), initial_version);
}

// Tests the rollback scenario
TEST_F(SessionHandlerTest, EngineRollbackDataTest) {
  handler_->SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  // Sends multiple requests three times.
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, mock_request_),
            EngineReloadResponse::ACCEPTED);
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, invalid_path_request_),
            EngineReloadResponse::ACCEPTED);
  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, invalid_data_request_),
            EngineReloadResponse::ACCEPTED);

  for (int i = 0; i < 3; ++i) {
    // Engine of 3, and 2 are unregistered.
    // The second best id (2, and 1) are used.
    uint64_t id = 0;
    ASSERT_TRUE(CreateSession(*handler_, &id));
    ASSERT_TRUE(DeleteSession(*handler_, id));
  }

  // Finally rollback to the new engine with the first request.
  EXPECT_EQ(handler_->GetDataVersion(), mock_version_);
}

// Tests the interaction with DataLoader in the situation where
// sessions exist in create session event.
TEST_F(SessionHandlerTest, EngineReloadSessionExistsTest) {
  handler_->SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  const absl::string_view initial_version = handler_->engine().GetDataVersion();

  const EngineInterface* old_engine_ptr = &(handler_->engine());

  // As a session is created before data is loaded, engine is not reloaded yet.
  uint64_t id1 = 0;
  ASSERT_TRUE(CreateSession(*handler_, &id1));
  EXPECT_EQ(handler_->GetDataVersion(), initial_version);
  EXPECT_EQ(&handler_->engine(), old_engine_ptr);

  ASSERT_EQ(SendMockEngineReloadRequest(*handler_, mock_request_),
            EngineReloadResponse::ACCEPTED);

  // Another session is created. Since the handler already holds one session
  // (id1), new data manager is not used.
  uint64_t id2 = 0;
  ASSERT_TRUE(CreateSession(*handler_, &id2));
  EXPECT_EQ(&handler_->engine(), old_engine_ptr);
  EXPECT_EQ(handler_->GetDataVersion(), initial_version);
  EXPECT_NE(handler_->GetDataVersion(), mock_version_);

  // All the sessions were deleted.
  ASSERT_TRUE(DeleteSession(*handler_, id1));
  ASSERT_TRUE(DeleteSession(*handler_, id2));

  // A new session is created. Since the handler holds no session, engine
  // reloads the new data manager.
  uint64_t id3 = 0;
  ASSERT_TRUE(CreateSession(*handler_, &id3));
  // New data is reloaded, but the engine is the same object.
  EXPECT_EQ(&handler_->engine(), old_engine_ptr);
  EXPECT_EQ(handler_->GetDataVersion(), mock_version_);
}

TEST_F(SessionHandlerTest, GetServerVersionTest) {
  auto engine = std::make_unique<MockEngine>();
  EXPECT_CALL(*engine, GetDataVersion())
      .WillRepeatedly(Return("24.20240101.01"));

  SessionHandler handler(std::move(engine));
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::GET_SERVER_VERSION);
  handler.EvalCommand(&command);
  EXPECT_EQ(command.output().server_version().data_version(), "24.20240101.01");
}

TEST_F(SessionHandlerTest, ReloadFromMinimalEngine) {
  std::unique_ptr<Engine> engine = Engine::CreateEngine();

  auto data_manager = std::make_unique<testing::MockDataManager>();
  absl::string_view data_version = "ReloadFromMinimalEngine";
  EXPECT_CALL(*data_manager, GetDataVersion())
      .WillRepeatedly(Return(data_version));

  SessionHandler handler(std::move(engine));
  handler.SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  EXPECT_NE(handler.GetDataVersion(), mock_version_);

  ASSERT_EQ(SendMockEngineReloadRequest(handler, mock_request_),
            EngineReloadResponse::ACCEPTED);

  // CreateSession updates the Engine including the Predictor.
  uint64_t id = 0;
  ASSERT_TRUE(CreateSession(handler, &id));
  EXPECT_EQ(handler.GetDataVersion(), mock_version_);
}

namespace {
class ReloadMockEngine : public MockEngine {
 public:
  MOCK_METHOD(bool, SendEngineReloadRequest,
              (const EngineReloadRequest& request), (override));
  MOCK_METHOD(bool, SendSupplementalModelReloadRequest,
              (const EngineReloadRequest& request), (override));
};
}  // namespace

TEST_F(SessionHandlerTest, EngineReloadDefaultPlatformBehavior) {
  auto engine = std::make_unique<::testing::StrictMock<ReloadMockEngine>>();
  constexpr bool kAllowsReloadByDefault = port::IsAndroid() || port::IsIos();
  if constexpr (kAllowsReloadByDefault) {
    EXPECT_CALL(*engine, SendEngineReloadRequest(::testing::Property(
                             &EngineReloadRequest::file_path,
                             mock_request_.file_path())))
        .WillOnce(Return(true));
    EXPECT_CALL(*engine, SendSupplementalModelReloadRequest(::testing::Property(
                             &EngineReloadRequest::file_path,
                             mock_request_.file_path())))
        .WillOnce(Return(true));
  } else {
    EXPECT_CALL(*engine, SendEngineReloadRequest).Times(0);
    EXPECT_CALL(*engine, SendSupplementalModelReloadRequest).Times(0);
  }

  SessionHandler handler(std::move(engine));
  EXPECT_EQ(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
                mock_request_.file_path()),
            kAllowsReloadByDefault);

  commands::Command reload_command;
  reload_command.mutable_input()->set_id(42);
  reload_command.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  *reload_command.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&reload_command));
  EXPECT_EQ(reload_command.output().id(), 42);
  if constexpr (kAllowsReloadByDefault) {
    EXPECT_EQ(reload_command.output().engine_reload_response().status(),
              EngineReloadResponse::ACCEPTED);
  } else {
    EXPECT_FALSE(reload_command.output().has_error_code());
    EXPECT_FALSE(reload_command.output().has_engine_reload_response());
  }

  commands::Command supplemental_command;
  supplemental_command.mutable_input()->set_id(99);
  supplemental_command.mutable_input()->set_type(
      commands::Input::RELOAD_SUPPLEMENTAL_MODEL);
  *supplemental_command.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&supplemental_command));
  EXPECT_EQ(supplemental_command.output().id(), 99);
  if constexpr (kAllowsReloadByDefault) {
    EXPECT_EQ(supplemental_command.output().engine_reload_response().status(),
              EngineReloadResponse::ACCEPTED);
  } else {
    EXPECT_FALSE(supplemental_command.output().has_error_code());
    EXPECT_FALSE(supplemental_command.output().has_engine_reload_response());
  }
}

TEST_F(SessionHandlerTest, EngineReloadPathValidationAndErrorHandling) {
  auto engine = std::make_unique<::testing::StrictMock<ReloadMockEngine>>();
  ReloadMockEngine* engine_ptr = engine.get();
  SessionHandler handler(std::move(engine));

  // Missing engine_reload_request fails before path checking.
  commands::Command missing_reload;
  missing_reload.mutable_input()->set_id(10);
  missing_reload.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  EXPECT_TRUE(handler.EvalCommand(&missing_reload));
  EXPECT_EQ(missing_reload.output().id(), 0);
  EXPECT_EQ(missing_reload.output().error_code(),
            commands::Output::SESSION_FAILURE);

  commands::Command missing_supplemental;
  missing_supplemental.mutable_input()->set_id(11);
  missing_supplemental.mutable_input()->set_type(
      commands::Input::RELOAD_SUPPLEMENTAL_MODEL);
  EXPECT_TRUE(handler.EvalCommand(&missing_supplemental));
  EXPECT_EQ(missing_supplemental.output().id(), 0);
  EXPECT_EQ(missing_supplemental.output().error_code(),
            commands::Output::SESSION_FAILURE);

  // Empty allow-list makes reload requests no-ops without invoking
  // EngineInterface.
  handler.SetAllowedEngineReloadPaths({});
  EXPECT_FALSE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      mock_request_.file_path()));

  commands::Command rejected_reload;
  rejected_reload.mutable_input()->set_id(12);
  rejected_reload.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  *rejected_reload.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&rejected_reload));
  EXPECT_EQ(rejected_reload.output().id(), 12);
  EXPECT_FALSE(rejected_reload.output().has_error_code());
  EXPECT_FALSE(rejected_reload.output().has_engine_reload_response());

  commands::Command rejected_supplemental;
  rejected_supplemental.mutable_input()->set_id(13);
  rejected_supplemental.mutable_input()->set_type(
      commands::Input::RELOAD_SUPPLEMENTAL_MODEL);
  *rejected_supplemental.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&rejected_supplemental));
  EXPECT_EQ(rejected_supplemental.output().id(), 13);
  EXPECT_FALSE(rejected_supplemental.output().has_error_code());
  EXPECT_FALSE(rejected_supplemental.output().has_engine_reload_response());

  // Specific allowed paths accept only matching paths and reject others.
  handler.SetAllowedEngineReloadPaths({mock_request_.file_path()});
  EXPECT_TRUE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      mock_request_.file_path()));
  EXPECT_FALSE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      "disallowed_path"));

  commands::Command unallowed_path_command;
  unallowed_path_command.mutable_input()->set_id(14);
  unallowed_path_command.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  unallowed_path_command.mutable_input()
      ->mutable_engine_reload_request()
      ->set_file_path("disallowed_path");
  EXPECT_TRUE(handler.EvalCommand(&unallowed_path_command));
  EXPECT_EQ(unallowed_path_command.output().id(), 14);
  EXPECT_FALSE(unallowed_path_command.output().has_error_code());
  EXPECT_FALSE(unallowed_path_command.output().has_engine_reload_response());

  EXPECT_CALL(*engine_ptr,
              SendEngineReloadRequest(::testing::Property(
                  &EngineReloadRequest::file_path, mock_request_.file_path())))
      .WillOnce(Return(true))
      .WillOnce(Return(false));
  EXPECT_CALL(*engine_ptr,
              SendSupplementalModelReloadRequest(::testing::Property(
                  &EngineReloadRequest::file_path, mock_request_.file_path())))
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  commands::Command accepted_reload;
  accepted_reload.mutable_input()->set_id(20);
  accepted_reload.mutable_input()->set_type(
      commands::Input::SEND_ENGINE_RELOAD_REQUEST);
  *accepted_reload.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&accepted_reload));
  EXPECT_EQ(accepted_reload.output().id(), 20);
  EXPECT_EQ(accepted_reload.output().engine_reload_response().status(),
            EngineReloadResponse::ACCEPTED);

  commands::Command failed_reload = accepted_reload;
  failed_reload.mutable_output()->Clear();
  EXPECT_TRUE(handler.EvalCommand(&failed_reload));
  EXPECT_EQ(failed_reload.output().id(), 0);
  EXPECT_EQ(failed_reload.output().error_code(),
            commands::Output::SESSION_FAILURE);

  commands::Command accepted_supplemental;
  accepted_supplemental.mutable_input()->set_id(21);
  accepted_supplemental.mutable_input()->set_type(
      commands::Input::RELOAD_SUPPLEMENTAL_MODEL);
  *accepted_supplemental.mutable_input()->mutable_engine_reload_request() =
      mock_request_;
  EXPECT_TRUE(handler.EvalCommand(&accepted_supplemental));
  EXPECT_EQ(accepted_supplemental.output().id(), 21);
  EXPECT_EQ(accepted_supplemental.output().engine_reload_response().status(),
            EngineReloadResponse::ACCEPTED);

  commands::Command failed_supplemental = accepted_supplemental;
  failed_supplemental.mutable_output()->Clear();
  EXPECT_TRUE(handler.EvalCommand(&failed_supplemental));
  EXPECT_EQ(failed_supplemental.output().id(), 0);
  EXPECT_EQ(failed_supplemental.output().error_code(),
            commands::Output::SESSION_FAILURE);

  // Replacing allowed paths clears previously allowed entries.
  handler.SetAllowedEngineReloadPaths({"other_allowed_path"});
  EXPECT_FALSE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      mock_request_.file_path()));
  EXPECT_TRUE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      "other_allowed_path"));

  // Wildcard kAllowAllEngineReloadPaths allows any path.
  handler.SetAllowedEngineReloadPaths(
      {SessionHandler::kAllowAllEngineReloadPaths});
  EXPECT_TRUE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      mock_request_.file_path()));
  EXPECT_TRUE(EngineReloadAccessorTestPeer(handler).IsEngineReloadPathAllowed(
      "arbitrary_path"));
}

TEST_F(SessionHandlerTest, AddUserHistoryRespectsPrivacySettings) {
  auto engine = std::make_unique<MockEngine>();
  // The normal configuration permits the command; disabled modes must not
  // reach the engine even when explicitly requested by the client.
  EXPECT_CALL(*engine, AddUserHistory("とうきょう", "東京"))
      .Times(2)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*engine, Reload()).WillRepeatedly(Return(true));
  SessionHandler handler(std::move(engine));

  commands::Command add_command;
  add_command.mutable_input()->set_type(commands::Input::ADD_USER_HISTORY);
  add_command.mutable_input()->mutable_user_history_data()->set_key(
      "とうきょう");
  add_command.mutable_input()->mutable_user_history_data()->set_value("東京");

  auto add_history = [&]() {
    add_command.mutable_output()->Clear();
    EXPECT_TRUE(handler.EvalCommand(&add_command));
    return add_command.output().error_code();
  };
  auto update_config = [&](const config::Config& new_config) {
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::SET_CONFIG);
    *command.mutable_input()->mutable_config() = new_config;
    EXPECT_TRUE(handler.EvalCommand(&command));
    EXPECT_EQ(command.output().error_code(),
              commands::Output::SESSION_SUCCESS);
  };

  config::Config config;
  config::ConfigHandler::GetDefaultConfig(&config);
  config.set_incognito_mode(false);
  config.set_history_learning_level(config::Config::DEFAULT_HISTORY);
  config.set_use_history_suggest(true);
  update_config(config);
  EXPECT_EQ(add_history(), commands::Output::SESSION_SUCCESS);

  // Incognito suppresses explicit user-history additions.
  config.set_incognito_mode(true);
  update_config(config);
  EXPECT_EQ(add_history(), commands::Output::SESSION_FAILURE);

  // Disabling learning suppresses explicit user-history additions.
  config.set_incognito_mode(false);
  config.set_history_learning_level(config::Config::NO_HISTORY);
  update_config(config);
  EXPECT_EQ(add_history(), commands::Output::SESSION_FAILURE);

  // User history suggestions disabled: no explicit history additions.
  config.set_history_learning_level(config::Config::DEFAULT_HISTORY);
  config.set_use_history_suggest(false);
  update_config(config);
  EXPECT_EQ(add_history(), commands::Output::SESSION_FAILURE);

  // Re-enabling all three settings restores the normal behavior.
  config.set_use_history_suggest(true);
  update_config(config);
  EXPECT_EQ(add_history(), commands::Output::SESSION_SUCCESS);
}

}  // namespace mozc
