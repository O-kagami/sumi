// Sumi-specific code. See LICENSE-SUMI.md.
#ifndef MOZC_CONFIG_CONFIG_COMMAND_H_
#define MOZC_CONFIG_CONFIG_COMMAND_H_

#include "config/config_handler.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"

namespace mozc::config {

// These construct the same revisioned response in the installed IME and in
// the Windows settings-only preview. The caller owns session refresh policy.
ConfigHandler::Snapshot ReadConfigReply(commands::Output& output);
ConfigHandler::Snapshot PatchConfigReply(const ConfigPatch& patch,
                                         commands::Output& output);

}  // namespace mozc::config

#endif  // MOZC_CONFIG_CONFIG_COMMAND_H_
