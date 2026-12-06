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

// Handler of mozc configuration.
#include "config/config_handler.h"

#include <cstdint>
#include <istream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/base/thread_annotations.h"
#include "absl/log/log.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/config_file_stream.h"
#include "base/hash.h"
#include "base/port.h"
#include "base/random.h"
#include "base/strings/assign.h"
#include "base/system_util.h"
#include "base/thread.h"
#include "base/version.h"
#include "base/vlog.h"
#include "config/roman_table_presets.h"
#include "config/sumi_font_catalog.h"
#include "config/sumi_input_modes.h"
#include "config/sumi_mode_icon_size.h"
#include "config/sumi_underline_level.h"
#include "protocol/config.pb.h"

#ifdef _WIN32
#include "base/win32/wide_char.h"
#include "base/win32/win_sandbox.h"
#endif  // _WIN32

namespace mozc {
namespace config {
namespace {

constexpr absl::string_view kFileNamePrefix = "user://config";

constexpr uint32_t kMozkeyDefaultDirectCommitKey =
    Config::DIRECT_COMMIT_KUTEN |
    Config::DIRECT_COMMIT_TOUTEN |
    Config::DIRECT_COMMIT_QUESTION_MARK |
    Config::DIRECT_COMMIT_EXCLAMATION_MARK |
    Config::DIRECT_COMMIT_OPEN_BRACKET |
    Config::DIRECT_COMMIT_CLOSE_BRACKET;

constexpr absl::string_view kCandidateHideConversionRow =
    "Conversion\tCtrl Delete\tDeleteSelectedCandidate";

bool MaybeMigrateCandidateHideCustomKeymap(Config* config) {
  if (config->session_keymap() != Config::CUSTOM ||
      config->custom_keymap_table().empty()) {
    return false;
  }

  bool has_conversion_delete_selected_candidate = false;
  bool conversion_ctrl_delete_is_occupied = false;

  for (absl::string_view line :
       absl::StrSplit(config->custom_keymap_table(), '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.front() == '#') {
      continue;
    }

    const std::vector<absl::string_view> columns =
        absl::StrSplit(line, '\t');
    if (columns.size() != 3) {
      continue;
    }

    const absl::string_view state = absl::StripAsciiWhitespace(columns[0]);
    const absl::string_view key = absl::StripAsciiWhitespace(columns[1]);
    const absl::string_view command_sequence =
        absl::StripAsciiWhitespace(columns[2]);

    if (state != "Conversion") {
      continue;
    }

    if (key == "Ctrl Delete") {
      conversion_ctrl_delete_is_occupied = true;
    }

    for (absl::string_view command :
         absl::StrSplit(command_sequence, '|', absl::SkipEmpty())) {
      if (absl::StripAsciiWhitespace(command) ==
          "DeleteSelectedCandidate") {
        has_conversion_delete_selected_candidate = true;
        break;
      }
    }
  }

  if (has_conversion_delete_selected_candidate ||
      conversion_ctrl_delete_is_occupied) {
    return false;
  }

  std::string table = config->custom_keymap_table();
  if (!table.empty() && table.back() != '\n') {
    table.push_back('\n');
  }
  table.append(kCandidateHideConversionRow.data(),
               kCandidateHideConversionRow.size());
  table.push_back('\n');
  config->set_custom_keymap_table(std::move(table));
  return true;
}

// Persist an explicit Zenz Space action only for CUSTOM tables which still
// use the original single-step Conversion Space behavior. Never overwrite
// a user's Zenz-specific binding or reinterpret a customized Space key.
constexpr absl::string_view kZenzRevertSpaceRow =
    "ZenzConversion\tSpace\tRevertZenzToMozc";

bool MaybeMigrateZenzRevertCustomKeymap(Config* config) {
  if (config->session_keymap() != Config::CUSTOM ||
      config->custom_keymap_table().empty()) {
    return false;
  }

  int conversion_space_rows = 0;
  bool conversion_space_is_convert_next = false;
  for (absl::string_view line :
       absl::StrSplit(config->custom_keymap_table(), '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const std::vector<absl::string_view> columns =
        absl::StrSplit(line, '\t');
    if (columns.size() != 3) {
      continue;
    }
    const absl::string_view state = absl::StripAsciiWhitespace(columns[0]);
    const absl::string_view key = absl::StripAsciiWhitespace(columns[1]);
    const absl::string_view value = absl::StripAsciiWhitespace(columns[2]);
    // An existing Zenz-specific Space binding is owned by the user.
    if (state == "ZenzConversion" && key == "Space") {
      return false;
    }
    if (state == "Conversion" && key == "Space") {
      ++conversion_space_rows;
      conversion_space_is_convert_next = (value == "ConvertNext");
    }
  }
  // No Space rule, duplicate Space rules, or a customized macro: do not alter.
  if (conversion_space_rows != 1 || !conversion_space_is_convert_next) {
    return false;
  }
  std::string table = config->custom_keymap_table();
  if (!table.empty() && table.back() != '\n') {
    table.push_back('\n');
  }
  table.append(kZenzRevertSpaceRow.data(), kZenzRevertSpaceRow.size());
  table.push_back('\n');
  config->set_custom_keymap_table(std::move(table));
  return true;
}

constexpr absl::string_view kZenzBlockCtrlDeleteRow =
    "ZenzConversion\tCtrl Delete\tBlockVisibleZenzCorrection";

bool MaybeMigrateZenzBlockCustomKeymap(Config* config) {
  if (config->session_keymap() != Config::CUSTOM ||
      config->custom_keymap_table().empty()) {
    return false;
  }

  int conversion_ctrl_delete_rows = 0;
  bool base_is_default_delete = false;
  for (absl::string_view line :
       absl::StrSplit(config->custom_keymap_table(), '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.front() == '#') continue;
    const std::vector<absl::string_view> columns = absl::StrSplit(line, '\t');
    if (columns.size() != 3) continue;
    const absl::string_view state = absl::StripAsciiWhitespace(columns[0]);
    const absl::string_view key = absl::StripAsciiWhitespace(columns[1]);
    const absl::string_view action = absl::StripAsciiWhitespace(columns[2]);
    // The generic Ctrl Delete key overlaps side-specific and Caps-qualified
    // bindings. A ZenzConversion rule also shadows LiveConversion fallback.
    // Never inject a generic binding if the user has any specialized Delete
    // assignment. The user can explicitly bind the new command in the editor.
    if ((state == "ZenzConversion" || state == "LiveConversion") &&
        key.find("Delete") != absl::string_view::npos) {
      return false;
    }
    if (state == "Conversion" && key == "Ctrl Delete") {
      ++conversion_ctrl_delete_rows;
      base_is_default_delete = action == "DeleteSelectedCandidate";
    }
  }
  if (conversion_ctrl_delete_rows != 1 || !base_is_default_delete) {
    return false;
  }

  std::string table = config->custom_keymap_table();
  if (!table.empty() && table.back() != '\n') table.push_back('\n');
  table.append(kZenzBlockCtrlDeleteRow.data(), kZenzBlockCtrlDeleteRow.size());
  table.push_back('\n');
  config->set_custom_keymap_table(std::move(table));
  return true;
}

// Preserve physical-Backspace editing when a legacy CUSTOM map inherits
// Conversion+Backspace=Cancel in live mode. Manual Zenz must instead inherit
// ordinary Conversion+Backspace; never create a ZenzConversion override.
// Preserve any explicit user specialized binding.
bool MaybeMigrateLiveBackspaceCustomKeymap(Config* config) {
  if (config->session_keymap() != Config::CUSTOM ||
      config->custom_keymap_table().empty()) {
    return false;
  }

  int conversion_backspace_rows = 0;
  bool is_single_cancel = false;
  bool has_live_backspace = false;
  for (absl::string_view line :
       absl::StrSplit(config->custom_keymap_table(), '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.front() == '#') continue;
    const std::vector<absl::string_view> columns = absl::StrSplit(line, '\t');
    if (columns.size() != 3) continue;
    const absl::string_view state = absl::StripAsciiWhitespace(columns[0]);
    const absl::string_view key = absl::StripAsciiWhitespace(columns[1]);
    const absl::string_view value = absl::StripAsciiWhitespace(columns[2]);
    if (key != "Backspace") continue;
    if (state == "Conversion") {
      ++conversion_backspace_rows;
      is_single_cancel = (value == "Cancel");
    } else if (state == "LiveConversion") {
      has_live_backspace = true;
    }
  }
  if (conversion_backspace_rows != 1 || !is_single_cancel ||
      has_live_backspace) {
    return false;
  }

  std::string table = config->custom_keymap_table();
  if (!table.empty() && table.back() != '\n') table.push_back('\n');
  table.append("LiveConversion\tBackspace\tBackspace\n");
  config->set_custom_keymap_table(std::move(table));
  return true;
}

// Run all migrations even when an earlier one changes the table.
bool MaybeMigrateMozkeyCustomKeymap(Config* config) {
  bool changed = MaybeMigrateCandidateHideCustomKeymap(config);
  if (MaybeMigrateZenzRevertCustomKeymap(config)) {
    changed = true;
  }
  if (MaybeMigrateZenzBlockCustomKeymap(config)) {
    changed = true;
  }
  if (MaybeMigrateLiveBackspaceCustomKeymap(config)) {
    changed = true;
  }
  return changed;
}

// Applies Mozkey-specific product defaults only to fields that have not been
// explicitly stored.  Keep this shared by normalization and the user-facing
// product-default accessor so that a fresh profile, an older profile missing
// newer fields, and "Reset to defaults" all resolve to the same values without
// overwriting explicit user choices.
// Reconcile only untouched system-managed rows. Custom rows always win.
// This is deterministic and idempotent; the catalog is embedded and offline.
void SyncEnglishPresetCatalog(Config* config) {
  if (!config->auto_update_english_presets()) return;
  using Entry = Config::EnglishInputException;
  const auto& catalog = ConfigHandler::RecommendedEnglishInputExceptions();
  std::map<std::string, const Entry*> official;
  for (const auto& item : catalog) {
    official.emplace(item.system_preset_id(), &item);
  }
  const std::set<std::string> suppressed(
      config->suppressed_english_preset_ids().begin(),
      config->suppressed_english_preset_ids().end());
  std::set<std::string> custom_inputs;
  for (const auto& rule : config->english_input_exceptions()) {
    if (rule.system_preset_id().empty()) custom_inputs.insert(rule.input());
  }
  auto* entries = config->mutable_english_input_exceptions();
  std::set<std::string> present;
  for (int i = entries->size() - 1; i >= 0; --i) {
    Entry* entry = entries->Mutable(i);
    const std::string id = entry->system_preset_id();
    if (id.empty()) continue;
    const auto it = official.find(id);
    if (it == official.end() || suppressed.count(id) != 0 ||
        custom_inputs.count(it->second->input()) != 0 ||
        !present.insert(id).second) {
      entries->DeleteSubrange(i, 1);
      continue;
    }
    // A managed row follows the packaged catalog's spelling and behavior.
    // User edits are converted to custom rows in the UI before being saved.
    *entry = *it->second;
  }
  for (const auto& preset : catalog) {
    if (entries->size() >= 4096) break;
    const std::string& id = preset.system_preset_id();
    if (present.count(id) != 0 || suppressed.count(id) != 0 ||
        custom_inputs.count(preset.input()) != 0) continue;
    *entries->Add() = preset;
  }
}

void ApplyMozkeyProductDefaults(Config* config) {
#if defined(SUMI_IME_PREVIEW)
  if (!config->has_use_mode_indicator()) {
    config->set_use_mode_indicator(false);
  }
#endif
  if (!config->has_use_live_conversion()) {
    config->set_use_live_conversion(true);
  }
  if (!config->has_show_live_conversion_ruby_window()) {
    config->set_show_live_conversion_ruby_window(true);
  }
  if (!config->has_show_candidate_window_on_initial_conversion()) {
    config->set_show_candidate_window_on_initial_conversion(true);
  }
  if (!config->has_use_direct_commit()) {
    config->set_use_direct_commit(true);
  }
  if (!config->has_direct_commit_key()) {
    config->set_direct_commit_key(kMozkeyDefaultDirectCommitKey);
  }
#if defined(SUMI_IME_PREVIEW)
  // Older Sumi profiles can already contain Mozkey's direct-commit mask.
  // A comma or full stop extends the composition rather than accepting it.
  config->set_direct_commit_key(
      config->direct_commit_key() &
      ~(Config::DIRECT_COMMIT_KUTEN | Config::DIRECT_COMMIT_TOUTEN));
#endif
  if (!config->has_use_zenz_live_correction()) {
#if defined(SUMI_IME_PREVIEW)
    config->set_use_zenz_live_correction(false);
#else
    config->set_use_zenz_live_correction(true);
#endif
  }
  if (!config->has_use_zenz_strict_reading_preservation()) {
    config->set_use_zenz_strict_reading_preservation(false);
  }
  if (!config->has_allow_zenz_emoji_changes()) {
    config->set_allow_zenz_emoji_changes(false);
  }
  if (!config->has_use_zenz_feedback_learning()) {
    config->set_use_zenz_feedback_learning(true);
  }
  // Inherit the original combined preference independently for each field.
  // Respect explicitly saved new values, even when they disagree with 1011.
  // A missing legacy preference has just received the Mozkey ON default.
  const bool legacy_zenz_feedback_learning =
      config->use_zenz_feedback_learning();
  if (!config->has_use_zenz_feedback_recording()) {
    config->set_use_zenz_feedback_recording(legacy_zenz_feedback_learning);
  }
  if (!config->has_use_zenz_feedback_reuse()) {
    config->set_use_zenz_feedback_reuse(legacy_zenz_feedback_learning);
  }
  if (!config->has_use_zenz_mozc_history_learning()) {
    config->set_use_zenz_mozc_history_learning(legacy_zenz_feedback_learning);
  }
  if (!config->has_use_zenz_feedback_min_key_length()) {
    config->set_use_zenz_feedback_min_key_length(true);
  }
  if (!config->has_zenz_feedback_min_key_length()) {
    config->set_zenz_feedback_min_key_length(7);
  }
  if (!config->has_use_zenz_auto_block_rejected_correction()) {
    config->set_use_zenz_auto_block_rejected_correction(true);
  }
  if (!config->has_use_zenz_live_correction_right_context()) {
    config->set_use_zenz_live_correction_right_context(true);
  }
  if (!config->has_use_realtime_conversion()) {
    config->set_use_realtime_conversion(false);
  }

#ifdef _WIN32
  // Pending-Roman presentation is a Windows TSF feature. Keep it disabled
  // by default so users opt in explicitly. Presence checks still preserve any
  // stored user choice, including an older explicit ON value.
  if (!config->has_dim_pending_roman_input()) {
    config->set_dim_pending_roman_input(false);
  }
  if (!config->has_pending_roman_dimness_percent()) {
    config->set_pending_roman_dimness_percent(85);
  }

#if defined(SUMI_IME_PREVIEW)
  // Sumi has one explicit TSF underline palette. Do not expose legacy color
  // overrides as active in Sumi, even if an older profile still has them set.
  config->set_use_custom_preedit_underline_color(false);
  config->set_use_custom_preedit_target_underline_color(false);
  config->set_use_custom_zenz_live_correction_underline_color(false);
#else
  // Default Windows TSF preedit underlines for Mozkey. Presence checks are
  // deliberate: older/fresh profiles get the product defaults, while any
  // explicitly stored user choice (including OFF or a custom color) is kept.
  if (!config->has_use_custom_preedit_underline_color()) {
    config->set_use_custom_preedit_underline_color(true);
  }
  if (!config->has_preedit_underline_color()) {
    config->set_preedit_underline_color(0x30dcc8);
  }
  if (!config->has_use_custom_preedit_target_underline_color()) {
    config->set_use_custom_preedit_target_underline_color(true);
  }
  if (!config->has_preedit_target_underline_color()) {
    config->set_preedit_target_underline_color(0xc1a5ab);
  }
#endif
#endif  // _WIN32
  if (!config->has_enable_english_input_exceptions()) {
    config->set_enable_english_input_exceptions(true);
  }
  if (!config->has_auto_update_english_presets()) {
    config->set_auto_update_english_presets(true);
  }
  SyncEnglishPresetCatalog(config);
}

void AddCharacterFormRule(const absl::string_view group,
                          const Config::CharacterForm preedit_form,
                          const Config::CharacterForm conversion_form,
                          Config* config) {
  Config::CharacterFormRule* rule = config->add_character_form_rules();
  rule->set_group(group);
  rule->set_preedit_character_form(preedit_form);
  rule->set_conversion_character_form(conversion_form);
}

bool GetPlatformSpecificDefaultEmojiSetting() {
  // Disable Unicode emoji conversion by default on specific platforms.
  bool use_emoji_conversion_default = true;
  if constexpr (port::IsAndroid()) {
    use_emoji_conversion_default = false;
  }
  return use_emoji_conversion_default;
}

Config CreateDefaultConfig() {
  Config config;
  config.set_session_keymap(ConfigHandler::GetDefaultKeyMap());

  constexpr Config::CharacterForm kFullWidth = Config::FULL_WIDTH;
  constexpr Config::CharacterForm kLastForm = Config::LAST_FORM;
  // "ア"
  AddCharacterFormRule("ア", kFullWidth, kFullWidth, &config);
  AddCharacterFormRule("A", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("0", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("(){}[]", kFullWidth, kLastForm, &config);
  AddCharacterFormRule(".,", kFullWidth, kLastForm, &config);
  // "。、",
  AddCharacterFormRule("。、", kFullWidth, kFullWidth, &config);
  // "・「」"
  AddCharacterFormRule("・「」", kFullWidth, kFullWidth, &config);
  AddCharacterFormRule("\"'", kFullWidth, kLastForm, &config);
  AddCharacterFormRule(":;", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("#%&@$^_|`\\", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("~", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("<>=+-/*", kFullWidth, kLastForm, &config);
  AddCharacterFormRule("?!", kFullWidth, kLastForm, &config);

  if (GetPlatformSpecificDefaultEmojiSetting()) {
    config.set_use_emoji_conversion(true);
  }

  return config;
}

void SetMetaData(Config* config) {
  GeneralConfig* general_config = config->mutable_general_config();
  general_config->set_config_version(kConfigVersion);
  general_config->set_last_modified_time(
      absl::ToUnixSeconds(Clock::GetAbslTime()));
  general_config->set_last_modified_product_version(Version::GetMozcVersion());
  general_config->set_platform(SystemUtil::GetOSVersionString());
}

void NormalizeConfig(Config* config) {
#ifdef NDEBUG
  // Delete the optional field from the config.
  config->clear_verbose_level();
  // Fall back if the default value is not the expected value.
  if (config->verbose_level() != 0) {
    config->set_verbose_level(0);
  }
#endif  // NDEBUG

  // Initialize platform specific configuration.
  if (config->session_keymap() == Config::NONE) {
    config->set_session_keymap(ConfigHandler::GetDefaultKeyMap());
  }

  if (GetPlatformSpecificDefaultEmojiSetting() &&
      !config->has_use_emoji_conversion()) {
    config->set_use_emoji_conversion(true);
  }

  ApplyMozkeyProductDefaults(config);
  if (!IsSumiModeIconSizeValid(config->windows_ime_mode_size_percent())) {
    config->clear_windows_ime_mode_size_percent();
  }
  if (!IsSumiInputModeMaskValid(config->sumi_enabled_input_modes())) {
    config->clear_sumi_enabled_input_modes();
  }
  // Keep the legacy booleans usable by older TIPs. A backup with an
  // out-of-range level falls back to its saved legacy value.
  if (IsSumiUnderlineLevelValid(config->sumi_hiragana_underline_level())) {
    config->set_sumi_bold_hiragana_underline(
        IsSumiUnderlineLevelBold(config->sumi_hiragana_underline_level()));
  } else {
    config->clear_sumi_hiragana_underline_level();
  }
  if (IsSumiUnderlineLevelValid(config->sumi_other_underline_level())) {
    config->set_sumi_bold_converted_underline(
        IsSumiUnderlineLevelBold(config->sumi_other_underline_level()));
  } else {
    config->clear_sumi_other_underline_level();
  }

  // Follows bundled preset revisions only while the saved snapshot is intact.
  NormalizeRomanTablePreset(config);
}

class ConfigHandlerImpl final {
 public:
  ConfigHandlerImpl()
      :  // <user_profile>/config1.db
        filename_(absl::StrFormat("%s%d.db", kFileNamePrefix, kConfigVersion)),
        default_config_(std::make_shared<Config>(CreateDefaultConfig())) {
    Reload();
  }

  std::shared_ptr<const Config> GetSharedConfig() const;
  std::shared_ptr<const Config> GetSharedDefaultConfig() const;

  ConfigHandler::Snapshot GetSnapshot() const ABSL_LOCKS_EXCLUDED(mutex_);
  ConfigPatch::Status PatchConfig(const ConfigPatch& patch,
                                  ConfigHandler::Snapshot& current)
      ABSL_LOCKS_EXCLUDED(mutex_);
  bool SetConfig(Config config) ABSL_LOCKS_EXCLUDED(mutex_);
  void Reload();

  void SetConfigFileName(absl::string_view filename)
      ABSL_LOCKS_EXCLUDED(mutex_);

  std::string GetConfigFileName() const ABSL_LOCKS_EXCLUDED(mutex_);

 private:
  bool SetConfigLocked(Config config) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  void ReloadLocked() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  void PublishConfig(std::shared_ptr<Config> config)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);

  struct Fingerprints {
    uint64_t config;   // Full normalized config.
    uint64_t content;  // Without the modification timestamp.
  };

  // Writes, reloads and deduplication use one lock. Readers only need the
  // immutable snapshot; they do not wait for disk I/O.
  std::string filename_ ABSL_GUARDED_BY(mutex_);
  std::optional<Fingerprints> persisted_ ABSL_GUARDED_BY(mutex_);
  // Start at a different revision in each process so settings clients cannot
  // accidentally apply a stale edit to a restarted server.
  uint64_t revision_ ABSL_GUARDED_BY(mutex_) = Random()();
  AtomicSharedPtr<Config> config_;
  std::shared_ptr<const Config> default_config_;
  mutable absl::Mutex mutex_;
};

ConfigHandlerImpl* GetConfigHandlerImpl() {
  static absl::NoDestructor<ConfigHandlerImpl> impl;
  return impl.get();
}

std::shared_ptr<const Config> ConfigHandlerImpl::GetSharedConfig() const {
  // TODO(all): use std::atomic<std::shared_ptr<T>> once it is fully supported.
  return config_.load();
}

std::shared_ptr<const Config> ConfigHandlerImpl::GetSharedDefaultConfig()
    const {
  return default_config_;
}

void ConfigHandlerImpl::PublishConfig(std::shared_ptr<Config> config) {
  mozc::internal::SetConfigVLogLevel(config->verbose_level());
  if (++revision_ == 0) {
    ++revision_;
  }
  config_.store(std::move(config));
}

ConfigHandler::Snapshot ConfigHandlerImpl::GetSnapshot() const {
  absl::ReaderMutexLock lock(mutex_);
  return {GetSharedConfig(), revision_};
}

ConfigPatch::Status ConfigHandlerImpl::PatchConfig(
    const ConfigPatch& patch, ConfigHandler::Snapshot& current) {
  absl::WriterMutexLock lock(mutex_);
  current = {GetSharedConfig(), revision_};
  const auto persist = [&](Config edited) {
    if (!SetConfigLocked(std::move(edited))) {
      return ConfigPatch::WRITE_FAILED;
    }
    current = {GetSharedConfig(), revision_};
    return ConfigPatch::SAVED;
  };
  if (patch.has_sumi_restore_config()) {
    if (!patch.has_expected_revision() ||
        patch.sumi_restore_config().ByteSizeLong() == 0) {
      return ConfigPatch::INVALID_PATCH;
    }
    if (patch.expected_revision() != current.revision) {
      return ConfigPatch::CONFLICT;
    }
    return persist(patch.sumi_restore_config());
  }

  const bool supports_underline_levels =
      patch.has_sumi_settings_with_underline_levels();
  const bool supports_input_width =
      supports_underline_levels || patch.has_sumi_settings_with_input_width();
  const bool supports_underline_styles =
      supports_input_width || patch.has_sumi_settings_with_underline_styles();
  const bool supports_script_underlines =
      supports_underline_styles || patch.has_sumi_settings_with_script_underlines();
  const bool supports_underline_visibility =
      supports_script_underlines ||
      patch.has_sumi_settings_with_underline_visibility();
  const bool has_underline_edit =
      supports_underline_visibility || patch.has_sumi_settings_with_underlines();
  const bool has_font_edit =
      has_underline_edit || patch.has_sumi_settings_with_fonts();
  const bool has_windows_edit =
      has_font_edit || patch.has_sumi_windows_settings();
  const bool supports_size =
      has_windows_edit || patch.has_sumi_settings_with_mode_size();
  const auto& settings =
      supports_underline_levels ? patch.sumi_settings_with_underline_levels()
      : supports_input_width ? patch.sumi_settings_with_input_width()
      : supports_underline_styles ? patch.sumi_settings_with_underline_styles()
      : supports_script_underlines ? patch.sumi_settings_with_script_underlines()
      : supports_underline_visibility ? patch.sumi_settings_with_underline_visibility()
      : has_underline_edit ? patch.sumi_settings_with_underlines()
      : has_font_edit ? patch.sumi_settings_with_fonts()
      : has_windows_edit ? patch.sumi_windows_settings()
      : supports_size ? patch.sumi_settings_with_mode_size()
                      : patch.sumi_settings();
  const bool change_size = settings.has_windows_ime_mode_size_percent();
  const bool change_indicator = settings.has_use_mode_indicator();
  const bool change_modes = settings.has_sumi_enabled_input_modes();
  const bool change_mode_font = settings.has_windows_ime_mode_font();
  const bool change_mode_weight = settings.has_windows_ime_mode_font_weight();
  const bool change_candidate_font =
      settings.has_sumi_candidate_font_id() ||
      settings.has_sumi_candidate_font_weight();
  const bool change_input_underline =
      settings.has_sumi_show_unconverted_underline();
  const bool change_converted_underline =
      settings.has_sumi_bold_converted_underline();
  const bool change_underline_visibility =
      settings.has_sumi_show_preedit_underlines();
  const bool change_hiragana_weight = settings.has_sumi_bold_hiragana_underline();
  const bool change_hiragana_pattern =
      settings.has_sumi_dashed_hiragana_underline();
  const bool change_target_emphasis =
      settings.has_sumi_emphasize_conversion_target();
  const bool change_digit_width = settings.has_sumi_half_width_digits();
  const bool change_symbol_width = settings.has_sumi_half_width_symbols();
  const bool change_hiragana_level = settings.has_sumi_hiragana_underline_level();
  const bool change_other_level = settings.has_sumi_other_underline_level();
  const bool invalid_levels =
      ((change_hiragana_level || change_other_level) &&
       !supports_underline_levels) ||
      (change_hiragana_level &&
       (change_hiragana_weight ||
        !IsSumiUnderlineLevelValid(settings.sumi_hiragana_underline_level()))) ||
      (change_other_level &&
       (change_converted_underline ||
        !IsSumiUnderlineLevelValid(settings.sumi_other_underline_level())));
  const bool invalid_size =
      change_size &&
      (!supports_size ||
       !IsSumiModeIconSizeValid(settings.windows_ime_mode_size_percent()));
  const bool invalid_modes = change_modes &&
      !IsSumiInputModeMaskValid(settings.sumi_enabled_input_modes());
  const bool invalid_font =
      (change_mode_weight &&
       (!has_font_edit || !change_mode_font)) ||
      (change_mode_font &&
       (!IsSumiTypefaceValid(settings.windows_ime_mode_font(),
                            settings.windows_ime_mode_font_weight()) ||
        (!has_font_edit &&
         settings.windows_ime_mode_font() >= kSumiLegacyModeFontCount))) ||
      (change_candidate_font &&
       (!has_font_edit || !settings.has_sumi_candidate_font_id() ||
        !settings.has_sumi_candidate_font_weight() ||
        !IsSumiCandidateTypefaceValid(settings.sumi_candidate_font_id(),
                                      settings.sumi_candidate_font_weight())));
  if (!patch.has_expected_revision() ||
      !(patch.has_use_live_conversion() || settings.has_use_live_conversion() ||
        change_mode_font || change_size || change_indicator || change_modes ||
        change_candidate_font || change_input_underline ||
        change_converted_underline || change_underline_visibility ||
        change_hiragana_weight || change_hiragana_pattern ||
        change_target_emphasis || change_digit_width || change_symbol_width ||
        change_hiragana_level || change_other_level) ||
      invalid_size || invalid_modes || invalid_font || invalid_levels ||
      ((change_input_underline || change_converted_underline) &&
       !has_underline_edit) ||
      (change_underline_visibility && !supports_underline_visibility) ||
      (change_hiragana_weight && !supports_script_underlines) ||
      ((change_hiragana_pattern || change_target_emphasis) &&
       !supports_underline_styles) ||
      ((change_digit_width || change_symbol_width) && !supports_input_width) ||
      (!has_windows_edit && (change_indicator || change_modes))) {
    return ConfigPatch::INVALID_PATCH;
  }
  if (patch.expected_revision() != current.revision) {
    return ConfigPatch::CONFLICT;
  }
  Config edited = *current.config;
  if (patch.has_use_live_conversion()) {
    edited.set_use_live_conversion(patch.use_live_conversion());
  } else if (settings.has_use_live_conversion()) {
    edited.set_use_live_conversion(settings.use_live_conversion());
  }
  if (change_mode_font) {
    // A V2–V4 client only knows the family. Keep the weight when it leaves
    // that family alone, and return to automatic when it switches families.
    if (change_mode_weight) {
      edited.set_windows_ime_mode_font_weight(
          settings.windows_ime_mode_font_weight());
    } else if (edited.windows_ime_mode_font() != settings.windows_ime_mode_font()) {
      edited.clear_windows_ime_mode_font_weight();
    }
    edited.set_windows_ime_mode_font(settings.windows_ime_mode_font());
  }
  if (change_candidate_font) {
    // In Sumi the main candidate window uses suggestion styling for both
    // prediction and manual conversion.
    const auto* family = FindSumiFont(settings.sumi_candidate_font_id());
    const auto weight = settings.sumi_candidate_font_weight();
    edited.set_suggest_window_font_name(
        family == nullptr ? std::string_view{} : family->name);
    edited.set_suggest_window_font_weight(weight == 0 ? 400 : weight);
  }
  if (change_size) {
    edited.set_windows_ime_mode_size_percent(
        settings.windows_ime_mode_size_percent());
  }
  if (change_indicator) {
    edited.set_use_mode_indicator(settings.use_mode_indicator());
  }
  if (change_modes) {
    edited.set_sumi_enabled_input_modes(settings.sumi_enabled_input_modes());
  }
  if (change_input_underline) {
    edited.set_sumi_show_unconverted_underline(
        settings.sumi_show_unconverted_underline());
  }
  if (change_converted_underline) {
    edited.set_sumi_bold_converted_underline(
        settings.sumi_bold_converted_underline());
    edited.clear_sumi_other_underline_level();
  }
  if (change_underline_visibility) {
    edited.set_sumi_show_preedit_underlines(
        settings.sumi_show_preedit_underlines());
  }
  if (change_hiragana_weight) {
    edited.set_sumi_bold_hiragana_underline(settings.sumi_bold_hiragana_underline());
    edited.clear_sumi_hiragana_underline_level();
  }
  if (change_hiragana_pattern) {
    edited.set_sumi_dashed_hiragana_underline(
        settings.sumi_dashed_hiragana_underline());
  }
  if (change_target_emphasis) {
    edited.set_sumi_emphasize_conversion_target(
        settings.sumi_emphasize_conversion_target());
  }
  if (change_digit_width) {
    edited.set_sumi_half_width_digits(settings.sumi_half_width_digits());
  }
  if (change_symbol_width) {
    edited.set_sumi_half_width_symbols(settings.sumi_half_width_symbols());
  }
  if (change_hiragana_level) {
    edited.set_sumi_hiragana_underline_level(settings.sumi_hiragana_underline_level());
  }
  if (change_other_level) {
    edited.set_sumi_other_underline_level(settings.sumi_other_underline_level());
  }
  return persist(std::move(edited));
}

bool ConfigHandlerImpl::SetConfig(Config config) {
  absl::WriterMutexLock lock(mutex_);
  return SetConfigLocked(std::move(config));
}

bool ConfigHandlerImpl::SetConfigLocked(Config config) {
  MaybeMigrateMozkeyCustomKeymap(&config);

  const uint64_t config_hash = CityFingerprint(config.SerializeAsString());

  // If the wire format of config is identical to the one of the previously
  // stored config, skip updating.
  if (persisted_ && persisted_->config == config_hash) {
    return true;
  }

  auto output_config = std::make_shared<Config>(std::move(config));

  // Fix config because `config` may be broken.
  NormalizeConfig(output_config.get());

  // If the wire format of the config w/o metadata is identical to the one of
  // the previous config, skip updating.
  output_config->mutable_general_config()->clear_last_modified_time();
  const uint64_t content_hash =
      CityFingerprint(output_config->SerializeAsString());
  if (persisted_ && persisted_->content == content_hash) {
    return true;
  }

  // Do not publish or deduplicate this attempted save until it is on disk.
  SetMetaData(output_config.get());
  const std::string serialized = output_config->SerializeAsString();

  MOZC_VLOG(1) << "Setting new config: " << filename_;
  if (!ConfigFileStream::AtomicUpdate(filename_, serialized)) {
    return false;
  }

#ifdef _WIN32
  ConfigFileStream::FixupFilePermission(filename_);
#endif  // _WIN32

#ifdef DEBUG
  const std::string debug_content = absl::StrCat(
      "# This is a text-based config file for debugging.\n"
      "# Nothing happens when you edit this file manually.\n",
      *output_config);
  ConfigFileStream::AtomicUpdate(absl::StrCat(filename_, ".txt"), debug_content);
#endif  // DEBUG

  persisted_ = Fingerprints{CityFingerprint(serialized), content_hash};
  PublishConfig(std::move(output_config));
  return true;
}

// Reload from file
void ConfigHandlerImpl::Reload() {
  absl::WriterMutexLock lock(mutex_);
  ReloadLocked();
}

void ConfigHandlerImpl::ReloadLocked() {
  MOZC_VLOG(1) << "Reloading config file: " << filename_;
  std::unique_ptr<std::istream> is(ConfigFileStream::OpenReadBinary(filename_));
  auto input_config = std::make_shared<Config>();
  bool loaded_from_file = false;

  if (is == nullptr) {
    LOG(ERROR) << filename_ << " is not found";
  } else if (!input_config->ParseFromIstream(is.get())) {
    LOG(ERROR) << filename_ << " is broken";
    input_config->Clear();  // revert to default setting
  } else {
    loaded_from_file = true;
  }

  // Close the input stream before AtomicUpdate() replaces the same file.
  // Windows can reject the atomic rename while the old config file is open.
  is.reset();

  // Persist only the CUSTOM-keymap migration before normalization so
  // unrelated product defaults remain represented by field absence.
  if (MaybeMigrateMozkeyCustomKeymap(input_config.get())) {
    SetMetaData(input_config.get());
    if (!ConfigFileStream::AtomicUpdate(filename_,
                                        input_config->SerializeAsString())) {
      LOG(ERROR) << "Failed to persist CUSTOM keymap migration: " << filename_;
      loaded_from_file = false;
    } else {
#ifdef _WIN32
      ConfigFileStream::FixupFilePermission(filename_);
#endif  // _WIN32
    }
  }

  // We set the default config when the file is missing or broken.
  NormalizeConfig(input_config.get());

  // Keep SetConfig()'s deduplication fingerprints synchronized with the config
  // installed by Reload().  Otherwise an identical value from a previous
  // config file (or before an external reload) can suppress a necessary write.
  // Missing/broken files and failed migrations cannot deduplicate a save.
  if (loaded_from_file) {
    Config without_modified_time = *input_config;
    without_modified_time.mutable_general_config()->clear_last_modified_time();
    persisted_ =
        Fingerprints{CityFingerprint(input_config->SerializeAsString()),
                     CityFingerprint(without_modified_time.SerializeAsString())};
  } else {
    persisted_.reset();
  }

  PublishConfig(std::move(input_config));
}

void ConfigHandlerImpl::SetConfigFileName(const absl::string_view filename) {
  absl::WriterMutexLock lock(mutex_);
  MOZC_VLOG(1) << "set new config file name: " << filename;
  strings::Assign(filename_, filename);
  ReloadLocked();
}

std::string ConfigHandlerImpl::GetConfigFileName() const {
  absl::ReaderMutexLock lock(mutex_);
  return filename_;
}
}  // namespace

Config ConfigHandler::GetCopiedConfig() { return *GetSharedConfig(); }

std::shared_ptr<const Config> ConfigHandler::GetSharedConfig() {
  return GetConfigHandlerImpl()->GetSharedConfig();
}

bool ConfigHandler::SetConfig(Config config) {
  return GetConfigHandlerImpl()->SetConfig(std::move(config));
}

ConfigHandler::Snapshot ConfigHandler::GetSnapshot() {
  return GetConfigHandlerImpl()->GetSnapshot();
}

ConfigPatch::Status ConfigHandler::PatchConfig(const ConfigPatch& patch,
                                               Snapshot& current) {
  return GetConfigHandlerImpl()->PatchConfig(patch, current);
}

// static
void ConfigHandler::GetDefaultConfig(Config* config) {
  *config = DefaultConfig();
}

Config ConfigHandler::GetProductDefaultConfig() {
  Config config = DefaultConfig();
  ApplyMozkeyProductDefaults(&config);
  return config;
}

const std::vector<Config::EnglishInputException>&
ConfigHandler::RecommendedEnglishInputExceptions() {
  static const std::vector<Config::EnglishInputException> presets = [] {
    struct Row {
      const char* input;
      const char* preferred;
      bool automatic;
    };
    static constexpr Row kCatalog[] = {
#include "config/english_preset_catalog.inc"
    };
    std::vector<Config::EnglishInputException> result;
    result.reserve(sizeof(kCatalog) / sizeof(kCatalog[0]));
    for (const auto& r : kCatalog) {
      Config::EnglishInputException preset;
      preset.set_input(r.input);
      preset.set_preferred(r.preferred);
      preset.set_behavior(r.automatic
          ? Config::EnglishInputException::AUTO_ASCII
          : Config::EnglishInputException::CANDIDATE_ONLY);
      preset.set_enabled(true);
      preset.set_system_preset_id(r.input);
      result.push_back(std::move(preset));
    }
    return result;
  }();
  return presets;
}

std::shared_ptr<const Config> ConfigHandler::GetSharedDefaultConfig() {
  return GetConfigHandlerImpl()->GetSharedDefaultConfig();
}

// static
const Config& ConfigHandler::DefaultConfig() {
  return *GetSharedDefaultConfig();  // NOLINT: The referenced object has static
                                     // lifetime.
}

// Reload from file
void ConfigHandler::Reload() { GetConfigHandlerImpl()->Reload(); }

void ConfigHandler::SetConfigFileNameForTesting(
    const absl::string_view filename) {
  GetConfigHandlerImpl()->SetConfigFileName(filename);
}

std::string ConfigHandler::GetConfigFileNameForTesting() {
  return GetConfigHandlerImpl()->GetConfigFileName();
}

Config::SessionKeymap ConfigHandler::GetDefaultKeyMap() {
  if constexpr (port::IsMacos()) {
    return Config::KOTOERI;
  } else if constexpr (port::IsChromeos()) {
    return Config::CHROMEOS;
  } else {
    return Config::MSIME;
  }
}

#ifdef _WIN32
// static
void ConfigHandler::FixupFilePermission() {
  ConfigFileStream::FixupFilePermission(GetConfigFileNameForTesting());
}
#endif  // _WIN32

}  // namespace config
}  // namespace mozc
