// Sumi-specific code. See LICENSE-SUMI.md.
#include "config/config_command.h"

namespace mozc::config {
namespace {

void SetSnapshot(const ConfigHandler::Snapshot& snapshot,
                 commands::Output& output) {
  *output.mutable_config() = *snapshot.config;
  output.set_config_revision(snapshot.revision);
}

}  // namespace

ConfigHandler::Snapshot ReadConfigReply(commands::Output& output) {
  auto snapshot = ConfigHandler::GetSnapshot();
  SetSnapshot(snapshot, output);
  return snapshot;
}

ConfigHandler::Snapshot PatchConfigReply(const ConfigPatch& patch,
                                         commands::Output& output) {
  ConfigHandler::Snapshot snapshot;
  output.set_config_patch_status(ConfigHandler::PatchConfig(patch, snapshot));
  SetSnapshot(snapshot, output);
  return snapshot;
}

}  // namespace mozc::config
