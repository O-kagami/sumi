// Sumi-specific code. See LICENSE-SUMI.md.
#include <cstdio>
#include <string>

#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/init_mozc.h"
#include "base/process_mutex.h"
#include "config/config_command.h"
#include "ipc/ipc.h"
#include "protocol/commands.pb.h"
#include "win32/sumi_settings/preview_environment.h"

namespace {

// Only the two revisioned settings commands are available here. No typing,
// user dictionary, inference, or conversion engine is loaded by this process.
class SettingsPreviewServer final : public mozc::IPCServer {
 public:
  SettingsPreviewServer()
      : mozc::IPCServer(sumi::settings::kPreviewEndpoint, 1, absl::Seconds(5)) {}

  bool Process(absl::string_view request, std::string* response) override {
    mozc::commands::Input input;
    mozc::commands::Output output;
    if (!input.ParseFromString(request)) {
      response->clear();
      return true;
    }
    output.set_id(input.id());
    switch (input.type()) {
      case mozc::commands::Input::GET_CONFIG:
        mozc::config::ReadConfigReply(output);
        break;
      case mozc::commands::Input::PATCH_CONFIG:
        mozc::config::PatchConfigReply(input.config_patch(), output);
        break;
      default:
        output.set_error_code(mozc::commands::Output::SESSION_FAILURE);
        break;
    }
    if (!output.SerializeToString(response)) {
      response->clear();
    }
    return true;
  }
};

}  // namespace

int main(int argc, char** argv) {
  using sumi::settings::kPreviewEndpoint;
  using sumi::settings::PreviewDirectory;
  using sumi::settings::UsePreviewProfile;

  if (!UsePreviewProfile(PreviewDirectory(), /*create=*/true)) {
    std::fputs("Cannot open the local Sumi preview profile.\n", stderr);
    return 1;
  }
  mozc::InitMozc(argv[0], &argc, &argv);
  mozc::ProcessMutex instance(kPreviewEndpoint);
  if (!instance.Lock()) {
    std::fputs("A settings preview server is already running here.\n", stderr);
    return 1;
  }
  SettingsPreviewServer server;
  if (!server.Connected()) {
    std::fputs("Cannot start the Sumi settings preview IPC endpoint.\n", stderr);
    return 1;
  }
  server.Loop();
  return 0;
}
