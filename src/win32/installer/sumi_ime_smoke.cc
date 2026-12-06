// Sumi-specific code. See LICENSE-SUMI.md.
// Exercises the installed Sumi session with synthetic input, not desktop keys.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <thread>

#include "base/win32/scoped_com.h"
#include "client/client.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "renderer/renderer_client.h"

#if !defined(SUMI_IME_PREVIEW) || !defined(_M_ARM64)
#error The smoke test must target the native Sumi trial.
#endif

namespace {

using mozc::commands::KeyEvent;
using mozc::commands::Output;
using mozc::commands::SessionCommand;

int Fail(const char* step) {
  std::fprintf(stderr, "SUMI_IME_SMOKE=FAIL (%s)\n", step);
  return 1;
}

int MeasureLiveConversion(mozc::client::Client& client) {
  using Clock = std::chrono::steady_clock;
  using Millis = std::chrono::duration<double, std::milli>;
  constexpr int kRuns = 30;
  std::array<double, kRuns> observed{};
  std::array<double, kRuns> server_call{};
  // Synthetic private input: don't touch desktop keys or train a profile.
  mozc::commands::Context context;
  context.set_is_private_input(true);
  Output output;
  const auto send = [&](SessionCommand::CommandType type) {
    SessionCommand command;
    command.set_type(type);
    if (type == SessionCommand::TURN_ON_IME) {
      command.set_composition_mode(mozc::commands::HIRAGANA);
    }
    return client.SendCommandWithContext(command, context, &output);
  };
  uint32_t delay_ms = 0;
  for (int run = -2; run < kRuns; ++run) {
    if (!send(SessionCommand::RESET_CONTEXT) || !send(SessionCommand::TURN_ON_IME)) {
      return Fail("private measurement reset");
    }
    auto last_key = Clock::now();
    for (const unsigned char ch : std::string_view("nihon")) {
      KeyEvent key;
      key.set_key_code(ch);
      last_key = Clock::now();
      if (!client.SendKeyWithContext(key, context, &output) || !output.consumed()) {
        return Fail("private measurement key");
      }
    }
    if (!output.live_conversion_pending() || !output.has_callback() ||
        output.callback().session_command().type() !=
            SessionCommand::APPLY_LIVE_CONVERSION) {
      return Fail("measurement requires delayed live conversion");
    }
    delay_ms = output.callback().delay_millisec();
    const auto callback = output.callback().session_command();
    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
    const auto apply = Clock::now();
    if (!client.SendCommandWithContext(callback, context, &output) ||
        !output.live_conversion() || output.live_conversion_pending()) {
      return Fail("private live conversion callback");
    }
    const auto end = Clock::now();
    if (run >= 0) {
      observed[run] = Millis(end - last_key).count();
      server_call[run] = Millis(end - apply).count();
    }
  }
  std::ranges::sort(observed);
  std::ranges::sort(server_call);
  std::printf("delay=%u ms, n=%d\n", delay_ms, kRuns);
  std::printf("last key to result p50/p95: %.2f/%.2f ms; "
              "callback IPC p50/p95: %.2f/%.2f ms\n",
              observed[14], observed[28], server_call[14], server_call[28]);
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  const bool stop_runtime =
      argc == 2 && std::string_view(argv[1]) == "--stop-runtime";
  const bool measure =
      argc == 2 && std::string_view(argv[1]) == "--measure-live-conversion";
  if (argc != 1 && !stop_runtime && !measure) {
    return Fail("usage: sumi_ime_smoke.exe [--stop-runtime|--measure-live-conversion]");
  }
  mozc::ScopedCOMInitializer com;
  if (FAILED(com.error_code())) {
    return Fail("COM initialization");
  }
  mozc::client::Client client;
  client.set_suppress_error_dialog(true);
  if (!client.IsValidRunLevel()) {
    return Fail("client run level");
  }
  if (stop_runtime) {
    // The trial has separate IPC endpoints from Mozkey. Shutdown syncs the
    // server's learning data and does not close any application hosting TSF.
    if (client.PingServer() && !client.Shutdown()) {
      return Fail("stop Sumi conversion server");
    }
    auto renderer = mozc::renderer::RendererClient::Create();
    renderer->set_suppress_error_dialog(true);
    if (!renderer->Shutdown(/*force=*/false)) {
      return Fail("stop Sumi renderer");
    }
    std::puts("SUMI_RUNTIME_STOP=OK");
    return 0;
  }
  if (!client.EnsureConnection()) {
    return Fail("server connection");
  }
  mozc::config::Config config;
  uint64_t revision = 0;
  if (!client.GetConfigSnapshot(config, revision) || revision == 0 ||
      config.use_zenz_live_correction()) {
    return Fail("Sumi config snapshot");
  }
  if (measure) {
    return MeasureLiveConversion(client);
  }

  Output output;
  SessionCommand on;
  on.set_type(SessionCommand::TURN_ON_IME);
  on.set_composition_mode(mozc::commands::HIRAGANA);
  if (!client.SendCommand(on, &output)) {
    return Fail("turn on hiragana input");
  }
  for (unsigned char ch : std::string_view("nihon")) {
    KeyEvent key;
    key.set_key_code(ch);
    if (!client.SendKey(key, &output) || !output.consumed()) {
      return Fail("romaji composition");
    }
  }
  KeyEvent key;
  key.set_special_key(KeyEvent::SPACE);
  if (!client.SendKey(key, &output) || !output.consumed() ||
      output.preedit().segment_size() == 0 ||
      !output.preedit().segment(0).is_converted()) {
    return Fail("conversion");
  }
  key.set_special_key(KeyEvent::ENTER);
  if (!client.SendKey(key, &output) || !output.has_result() ||
      output.result().value() != "日本" || output.has_preedit()) {
    return Fail("commit");
  }
  std::puts("SUMI_IME_SMOKE=PASS (Sumi IPC, romaji, conversion, commit)");
  return 0;
}
