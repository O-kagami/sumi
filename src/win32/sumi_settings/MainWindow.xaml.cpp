// Sumi-specific code. See LICENSE-SUMI.md.
#include "pch.h"

#include <chrono>
#include <string>

#include <winrt/Microsoft.UI.Interop.h>

#include "../../config/sumi_font_catalog.h"
#include "../../config/sumi_mode_icon_size.h"
#include "MainWindow.xaml.h"
#include "resource.h"

#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

namespace winrt::SumiSettings::implementation {
namespace {

using Microsoft::UI::Xaml::Controls::ComboBox;
using Microsoft::UI::Xaml::Controls::ComboBoxItem;
using Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs;
using Microsoft::UI::Xaml::Controls::Slider;
using Microsoft::UI::Xaml::Controls::Primitives::RangeBaseValueChangedEventArgs;
using Microsoft::UI::Xaml::RoutedEventArgs;
using Microsoft::UI::Xaml::Visibility;
using Microsoft::UI::Xaml::WindowActivationState;
using Windows::Foundation::IInspectable;

struct BackendResult {
  SumiSettingsStatus status = kSettingsUnavailable;
  SumiSettingsSnapshotV11 snapshot{};
};

const SumiSettingsEditV4& CoreEdit(const SumiSettingsEditV11& edit) {
  return edit.base.base.base.base.base;
}

enum HiraganaLineStyleIndex { kHidden, kSolid, kDashed };

BackendResult CallBackend(HMODULE module, bool save, uint64_t revision,
                          const SumiSettingsEditV11& edit) {
  if (module == nullptr) {
    return {};
  }

  BackendResult result;
  if (save) {
    const auto apply = reinterpret_cast<decltype(&SumiPatchSettingsV11)>(
        GetProcAddress(module, "SumiPatchSettingsV11"));
    if (apply != nullptr) {
      result.status = apply(revision, &edit, &result.snapshot);
    }
  } else {
    const auto read = reinterpret_cast<decltype(&SumiReadSettingsV11)>(
        GetProcAddress(module, "SumiReadSettingsV11"));
    if (read != nullptr) {
      result.status = read(&result.snapshot);
    }
  }
  return result;
}

constexpr const wchar_t* WeightLabel(uint32_t weight) {
  switch (weight) {
    case 300: return L"細字 (Light)";
    case 400: return L"標準 (Regular)";
    case 500: return L"やや太字 (Medium)";
    case 600: return L"中太字 (SemiBold)";
    case 700: return L"太字 (Bold)";
    case 900: return L"極太字 (Black)";
    default: return L"フォントの既定";
  }
}

uint32_t SelectedWeight(const ComboBox& box) {
  const auto item = box.SelectedItem().try_as<ComboBoxItem>();
  return item ? unbox_value<uint32_t>(item.Tag()) : 0;
}

void SelectWeights(const ComboBox& box, int32_t font, uint32_t preferred,
                   bool candidate) {
  using namespace mozc::config;
  const auto valid = candidate ? IsSumiCandidateTypefaceValid
                               : IsSumiTypefaceValid;
  if (!valid(font, preferred)) {
    preferred = candidate && FindSumiFont(font) ? 400 : 0;
  }
  auto items = single_threaded_vector<IInspectable>();
  int32_t selected = -1;
  for (uint32_t weight = 0; weight <= 900; weight += 100) {
    if (!valid(font, weight)) {
      continue;
    }
    ComboBoxItem item;
    item.Content(box_value(hstring{WeightLabel(weight)}));
    item.Tag(box_value(weight));
    if (preferred == weight) {
      selected = static_cast<int32_t>(items.Size());
    }
    items.Append(item);
  }
  box.ItemsSource(items);
  box.SelectedIndex(selected);
}

}  // namespace

HMODULE MainWindow::BackendModule() {
  // Do not search the working directory or the user's PATH for the bridge.
  static const HMODULE module = ::LoadLibraryExW(
      L"sumi_settings_backend.dll", nullptr,
      LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  return module;
}

MainWindow::MainWindow() {
  InitializeComponent();
  CandidateFont().Items().Append(box_value(hstring{L"システムの既定"}));
  for (const auto& font : mozc::config::kSumiFontFamilies) {
    ModeIconFont().Items().Append(box_value(hstring{font.label}));
    CandidateFont().Items().Append(box_value(hstring{font.label}));
  }
  SettingsNavigation().SelectionChanged({this, &MainWindow::OnSectionChanged});
  SettingsNavigation().SelectedItem(InputNav());
  const auto size = ModeIconSize();
  size.Minimum(mozc::config::kSumiModeIconMinPercent);
  size.Maximum(mozc::config::kSumiModeIconMaxPercent);
  size.Value(mozc::config::kSumiModeIconDefaultPercent);
  // A shared resource handle stays valid for the lifetime of the window.
  const HICON icon =
      ::LoadIconW(::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_SUMI_APP));
  winrt::check_bool(icon != nullptr);
  AppWindow().SetIcon(winrt::Microsoft::UI::GetIconIdFromIcon(icon));
#if defined(SUMI_IME_PREVIEW)
  Title(L"Sumi 設定 — IME 試験版");
  ScopeNote().Text(L"この設定は Sumi にだけ適用されます。他の IME は変更しません。");
  DictionaryScope().Text(L"辞書の変更は Sumi の変換にだけ反映されます。");
#else
  DiagnosticsNav().Visibility(Visibility::Collapsed);
#endif
  AppWindow().Closing([weak = get_weak()](auto const&, auto const& args) {
    if (auto window = weak.get()) {
      const bool pending = window->save_timer_.IsRunning();
      if (window->busy_ || window->dictionary_busy_ || pending) {
        window->close_requested_ = true;
        args.Cancel(true);
        if (pending && !window->busy_ && window->CanSave()) {
          window->RunOperation(true);
        }
      }
    }
  });
  save_timer_ = DispatcherQueue().CreateTimer();
  save_timer_.Interval(std::chrono::milliseconds(300));
  save_timer_.IsRepeating(false);
  save_timer_.Tick([weak = get_weak()](auto const&, auto const&) {
    if (auto window = weak.get(); window && window->CanSave()) {
      window->RunOperation(true);
    }
  });
  retry_timer_ = DispatcherQueue().CreateTimer();
  retry_timer_.Interval(std::chrono::seconds(3));
  retry_timer_.Tick([weak = get_weak()](auto const&, auto const&) {
    if (auto window = weak.get(); window && window->active_ && !window->busy_) {
      window->RunOperation(false);
    }
  });
  Content().as<Microsoft::UI::Xaml::FrameworkElement>().Loaded(
      [weak = get_weak()](auto const&, auto const&) {
        if (auto window = weak.get();
            window && window->SavedCoreSettings().revision == 0 &&
            !window->busy_) {
          window->RunOperation(false);
        }
      });
  Activated([weak = get_weak()](auto const&, auto const& args) {
    if (auto window = weak.get()) {
      const bool active =
          args.WindowActivationState() != WindowActivationState::Deactivated;
      if (window->active_ == active) {
        return;
      }
      window->active_ = active;
      window->RefreshRetryTimer();
      if (active && !window->busy_ && !window->save_timer_.IsRunning()) {
        window->RunOperation(false);
      }
      if (active && window->DiagnosticsPage().Visibility() == Visibility::Visible) {
        window->RunDiagnostics(DiagnosticAction::kRead);
      }
    }
  });
  Closed([weak = get_weak()](auto const&, auto const&) {
    if (auto window = weak.get()) {
      window->active_ = false;
      window->retry_timer_.Stop();
      window->save_timer_.Stop();
    }
  });
}

void MainWindow::OnSectionChanged(
    Microsoft::UI::Xaml::Controls::NavigationView const&,
    Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const& args) {
  const auto item = args.SelectedItemContainer();
  if (item == nullptr) {
    return;
  }
  const bool dictionary = item == DictionaryNav();
  const bool backup = item == BackupNav();
  const bool diagnostics = item == DiagnosticsNav();
  PreferencesPage().Visibility(dictionary || backup || diagnostics
                                   ? Visibility::Collapsed : Visibility::Visible);
  DictionaryPage().Visibility(dictionary ? Visibility::Visible
                                         : Visibility::Collapsed);
  BackupPage().Visibility(backup ? Visibility::Visible : Visibility::Collapsed);
  DiagnosticsPage().Visibility(diagnostics ? Visibility::Visible
                                           : Visibility::Collapsed);
  InputPage().Visibility(item == InputNav() ? Visibility::Visible
                                            : Visibility::Collapsed);
  AppearancePage().Visibility(item == AppearanceNav() ? Visibility::Visible
                                                       : Visibility::Collapsed);
  if (dictionary && dictionary_.status != kDictionaryOk && !dictionary_busy_) {
    LoadDictionary(0, L"", 0);
  }
  if (diagnostics) {
    RunDiagnostics(DiagnosticAction::kRead);
  }
}

bool MainWindow::FinishPendingClose(bool can_close) {
  if (!can_close) {
    close_requested_ = false;
  }
  if (!close_requested_ || busy_ || dictionary_busy_) {
    return false;
  }
  if (save_timer_.IsRunning() && CanSave()) {
    RunOperation(true);
    return true;
  }
  close_requested_ = false;
  Close();
  return true;
}

void MainWindow::OnEdited(IInspectable const&, RoutedEventArgs const&) {
  QueueSave();
}

void MainWindow::OnHalfAsciiGroupToggled(IInspectable const&,
                                        RoutedEventArgs const&) {
  using namespace mozc::config;
  if (updating_controls_ || busy_ || !connected_) {
    return;
  }
  const bool enabled = HalfAsciiGroup().IsOn();
  const uint32_t modes = CoreEdit(GetEdit()).enabled_input_modes;
  if (enabled == ((modes & kSumiHalfAsciiModes) != 0)) {
    return;  // The parent is also updated from the individual choices.
  }
  if (!enabled && !IsSumiInputModeMaskValid(modes & ~kSumiHalfAsciiModes)) {
    RefreshControls();
    return;
  }
  updating_controls_ = true;
  HalfAsciiMode().IsOn(enabled);
  HalfAsciiWithoutConversion().IsOn(enabled);
  updating_controls_ = false;
  QueueSave();  // Save both changes in one input-mode mask.
}

void MainWindow::OnFontChanged(IInspectable const& sender,
                               SelectionChangedEventArgs const&) {
  if (updating_controls_) {
    return;
  }
  const bool candidate = sender == CandidateFont();
  const auto weights = candidate ? CandidateFontWeight() : ModeIconWeight();
  const int32_t font = candidate ? CandidateFont().SelectedIndex() - 1
                                 : ModeIconFont().SelectedIndex();
  updating_controls_ = true;
  SelectWeights(weights, font, SelectedWeight(weights), candidate);
  updating_controls_ = false;
  QueueSave();
}

void MainWindow::OnFontWeightChanged(IInspectable const&,
                                     SelectionChangedEventArgs const&) {
  QueueSave();
}

void MainWindow::OnSizeChanged(IInspectable const& sender,
                              RangeBaseValueChangedEventArgs const& args) {
  std::wstring header = L"タスクバーの入力モードの文字サイズ：";
  header += std::to_wstring(static_cast<uint32_t>(args.NewValue()));
  header += L'%';
  sender.as<Slider>().Header(box_value(hstring{header}));
  QueueSave();
}

void MainWindow::OnUnderlineWeightChanged(
    IInspectable const&, RangeBaseValueChangedEventArgs const&) {
  QueueSave();
}

void MainWindow::OnHiraganaLineStyleChanged(
    IInspectable const&, SelectionChangedEventArgs const&) {
  QueueSave();
}

void MainWindow::OnRetrySave(IInspectable const&, RoutedEventArgs const&) {
  if (CanSave()) {
    RunOperation(true);
  }
}

std::array<Microsoft::UI::Xaml::Controls::ToggleSwitch,
           mozc::config::kSumiInputModeCount> MainWindow::InputModeOptions() {
  // Indexed by CompositionMode. The saved DIRECT bit now controls whether
  // 「半角英数字 → 変換なし」 can be selected in Sumi's menu.
  return {HalfAsciiWithoutConversion(), HiraganaMode(), FullKatakanaMode(),
          HalfAsciiMode(), FullAsciiMode(), HalfKatakanaMode()};
}

SumiSettingsEditV11 MainWindow::GetEdit() {
  SumiSettingsEditV11 request{};
  auto& input_width = request.base;
  auto& underlines = input_width.base;
  auto& preferences = underlines.base;
  auto& typefaces = preferences.base;
  auto& edit = typefaces.base;
  const auto& saved = SavedCoreSettings();
  const auto& saved_width = saved_.base;
  const auto& saved_underlines = saved_width.base;
  const auto& saved_preferences = saved_underlines.base;
  const auto& saved_typefaces = saved_preferences.base;
  if (saved.revision == 0) {
    return request;
  }
  edit.live_conversion = LiveConversion().IsOn();
  const int32_t font_index = ModeIconFont().SelectedIndex();
  edit.mode_icon_font = static_cast<SumiModeIconFont>(font_index);
  if (edit.live_conversion != saved.live_conversion) {
    edit.fields |= kEditLiveConversion;
  }
  input_width.half_width_digits = HalfWidthDigits().IsOn();
  if (input_width.half_width_digits != saved_width.half_width_digits) {
    edit.fields |= kEditDigitWidth;
  }
  input_width.half_width_symbols = HalfWidthSymbols().IsOn();
  if (input_width.half_width_symbols != saved_width.half_width_symbols) {
    edit.fields |= kEditSymbolWidth;
  }
  typefaces.mode_icon_weight = SelectedWeight(ModeIconWeight());
  if (font_index >= 0 &&
      (edit.mode_icon_font != saved.mode_icon_font ||
       typefaces.mode_icon_weight != saved_typefaces.mode_icon_weight)) {
    edit.fields |= kEditModeIconFont | kEditModeIconWeight;
  }
  const int32_t candidate_index = CandidateFont().SelectedIndex();
  typefaces.candidate_font = candidate_index - 1;
  typefaces.candidate_font_weight = SelectedWeight(CandidateFontWeight());
  if (candidate_index >= 0 &&
      (typefaces.candidate_font != saved_typefaces.candidate_font ||
       typefaces.candidate_font_weight != saved_typefaces.candidate_font_weight)) {
    edit.fields |= kEditCandidateTypeface;
  }
  edit.mode_icon_size_percent = static_cast<uint32_t>(ModeIconSize().Value());
  if (edit.mode_icon_size_percent != saved.mode_icon_size_percent) {
    edit.fields |= kEditModeIconSize;
  }
  edit.mode_indicator = ModeIndicator().IsOn();
  if (edit.mode_indicator != saved.mode_indicator) {
    edit.fields |= kEditModeIndicator;
  }
  const int32_t line_style = HiraganaLineStyle().SelectedIndex();
  if (line_style >= 0) {
    preferences.show_unconverted_underline = line_style != kHidden;
    underlines.dashed_hiragana_underline =
        line_style == kHidden ? saved_underlines.dashed_hiragana_underline
                              : line_style == kDashed;
    if (preferences.show_unconverted_underline !=
            saved_preferences.show_unconverted_underline ||
        underlines.dashed_hiragana_underline !=
            saved_underlines.dashed_hiragana_underline) {
      edit.fields |= kEditUnconvertedUnderline | kEditHiraganaUnderlinePattern;
    }
  }
  preferences.show_preedit_underlines = PreeditUnderlines().IsOn();
  if (preferences.show_preedit_underlines !=
      saved_preferences.show_preedit_underlines) {
    edit.fields |= kEditPreeditUnderlines;
  }
  request.hiragana_underline_level =
      static_cast<uint32_t>(HiraganaUnderlineWeight().Value() + 0.5);
  if (request.hiragana_underline_level != saved_.hiragana_underline_level) {
    edit.fields |= kEditHiraganaUnderlineLevel;
  }
  request.other_underline_level =
      static_cast<uint32_t>(OtherUnderlineWeight().Value() + 0.5);
  if (request.other_underline_level != saved_.other_underline_level) {
    edit.fields |= kEditOtherUnderlineLevel;
  }
  underlines.emphasize_conversion_target = EmphasizeConversionTarget().IsOn();
  if (underlines.emphasize_conversion_target !=
      saved_underlines.emphasize_conversion_target) {
    edit.fields |= kEditConversionTargetEmphasis;
  }
  const auto modes = InputModeOptions();
  for (int i = 0; i < mozc::config::kSumiInputModeCount; ++i) {
    if (modes[i].IsOn()) {
      edit.enabled_input_modes |= mozc::config::SumiInputModeBit(i);
    }
  }
  if (edit.enabled_input_modes != saved.enabled_input_modes) {
    edit.fields |= kEditEnabledInputModes;
  }
  return request;
}

bool MainWindow::CanSave() {
  if (!connected_ || busy_) {
    return false;
  }
  const auto edit = CoreEdit(GetEdit());
  return edit.fields != 0 &&
         mozc::config::IsSumiInputModeMaskValid(edit.enabled_input_modes);
}

void MainWindow::QueueSave() {
  if (updating_controls_ || !save_timer_ || busy_ || !connected_) {
    return;
  }
  save_timer_.Stop();
  if (!CoreEdit(GetEdit()).fields) {
    save_needs_retry_ = false;
    StatusText().Text(L"変更は自動的に保存されます。");
  } else if (!save_needs_retry_ && CanSave()) {
    StatusText().Text(L"変更を自動保存します…");
    save_timer_.Start();
  }
  RefreshControls();
}

void MainWindow::RefreshRetryTimer() {
  // No polling while connected. Retry a server that is still starting or
  // temporarily unavailable only while the settings window is active.
  if (active_ && !connected_) {
    if (!retry_timer_.IsRunning()) {
      retry_timer_.Start();
    }
  } else {
    retry_timer_.Stop();
  }
}

void MainWindow::RefreshControls() {
  const bool ready = !busy_ && connected_;
  LiveConversion().IsEnabled(ready);
  HalfWidthDigits().IsEnabled(ready);
  HalfWidthSymbols().IsEnabled(ready);
  ModeIndicator().IsEnabled(ready);
  PreeditUnderlines().IsEnabled(ready);
  const bool show_underlines = ready && PreeditUnderlines().IsOn();
  HiraganaLineStyle().IsEnabled(show_underlines);
  HiraganaUnderlineWeight().IsEnabled(
      show_underlines && HiraganaLineStyle().SelectedIndex() > kHidden);
  OtherUnderlineWeight().IsEnabled(show_underlines);
  EmphasizeConversionTarget().IsEnabled(show_underlines);
  ModeIconFont().IsEnabled(ready);
  ModeIconWeight().IsEnabled(ready);
  CandidateFont().IsEnabled(ready);
  CandidateFontWeight().IsEnabled(ready && CandidateFont().SelectedIndex() > 0);
  ModeIconSize().IsEnabled(ready);
  const auto edit = CoreEdit(GetEdit());
  ExportSettingsButton().IsEnabled(ready && edit.fields == 0);
  RestoreSettingsButton().IsEnabled(ready && edit.fields == 0);
  const auto modes = InputModeOptions();
  using namespace mozc::config;
  const uint32_t active = edit.enabled_input_modes & kSumiActiveInputModes;
  const bool half_ascii_enabled =
      (edit.enabled_input_modes & kSumiHalfAsciiModes) != 0;
  if (HalfAsciiGroup().IsOn() != half_ascii_enabled) {
    HalfAsciiGroup().IsOn(half_ascii_enabled);
  }
  HalfAsciiGroup().IsEnabled(
      ready && (!half_ascii_enabled ||
                IsSumiInputModeMaskValid(edit.enabled_input_modes &
                                        ~kSumiHalfAsciiModes)));
  for (int i = 0; i < mozc::config::kSumiInputModeCount; ++i) {
    // Prevent turning off the last conversion mode. Pass-through is independent.
    const uint32_t bit = SumiInputModeBit(i);
    const bool group_available =
        (bit & kSumiHalfAsciiModes) == 0 || half_ascii_enabled;
    modes[i].IsEnabled(ready && group_available && active != bit);
  }
  RetrySaveButton().Visibility(save_needs_retry_ && edit.fields != 0
                                   ? Visibility::Visible
                                   : Visibility::Collapsed);
  RetrySaveButton().IsEnabled(CanSave());
}

fire_and_forget MainWindow::RunOperation(bool save) {
  const auto lifetime = get_strong();
  const apartment_context ui;
  const uint64_t revision = SavedCoreSettings().revision;
  const auto request = GetEdit();
  const auto& input_width = request.base;
  const auto& underlines = input_width.base;
  const auto& preferences = underlines.base;
  const auto& typefaces = preferences.base;
  const auto& edit = typefaces.base;
  const bool was_connected = connected_;
  if (save) {
    save_timer_.Stop();
  }
  busy_ = true;
  RefreshControls();
  if (save || (revision == 0 && StatusText().Text().empty())) {
    StatusText().Text(save ? L"保存しています…" : L"読み込んでいます…");
  }

  co_await resume_background();
  const BackendResult result =
      CallBackend(BackendModule(), save, revision, request);
  co_await ui;

  busy_ = false;
  if (save) {
    save_needs_retry_ = result.status != kSettingsOk;
  }
  if (FinishPendingClose(!save || result.status == kSettingsOk)) {
    co_return;
  }
  switch (result.status) {
    case kSettingsOk:
    case kSettingsConflict: {
      const bool conflict = result.status == kSettingsConflict;
      const bool saved = save && !conflict;
      // Refresh untouched controls, but keep an in-progress edit. A conflict
      // updates the revision only after telling the user to review and retry.
      const uint32_t keep = saved ? 0 : edit.fields;
      saved_ = result.snapshot;
      const auto& snapshot = SavedCoreSettings();
      const bool other_change = revision != 0 && revision != snapshot.revision;
      const auto& saved_width = saved_.base;
      const auto& saved_underlines = saved_width.base;
      const auto& saved_preferences = saved_underlines.base;
      const auto& saved_typefaces = saved_preferences.base;
      connected_ = true;
      updating_controls_ = true;
      LiveConversion().IsOn(keep & kEditLiveConversion ? edit.live_conversion
                                                     : snapshot.live_conversion);
      HalfWidthDigits().IsOn(keep & kEditDigitWidth ? input_width.half_width_digits
                                                   : saved_width.half_width_digits);
      HalfWidthSymbols().IsOn(keep & kEditSymbolWidth ? input_width.half_width_symbols
                                                     : saved_width.half_width_symbols);
      const auto mode_font = static_cast<int32_t>(
          keep & kEditModeIconFont ? edit.mode_icon_font : snapshot.mode_icon_font);
      const int32_t candidate_font = keep & kEditCandidateTypeface
                                         ? typefaces.candidate_font
                                         : saved_typefaces.candidate_font;
      ModeIconFont().SelectedIndex(mode_font);
      SelectWeights(ModeIconWeight(), mode_font,
                    keep & kEditModeIconWeight ? typefaces.mode_icon_weight
                                               : saved_typefaces.mode_icon_weight,
                    /*candidate=*/false);
      CandidateFont().SelectedIndex(candidate_font + 1);
      SelectWeights(CandidateFontWeight(), candidate_font,
                    keep & kEditCandidateTypeface
                        ? typefaces.candidate_font_weight
                        : saved_typefaces.candidate_font_weight,
                    /*candidate=*/true);
      ModeIconSize().Value(keep & kEditModeIconSize
                               ? edit.mode_icon_size_percent
                               : snapshot.mode_icon_size_percent);
      ModeIndicator().IsOn(keep & kEditModeIndicator ? edit.mode_indicator
                                                    : snapshot.mode_indicator);
      const bool show_hiragana =
          keep & kEditUnconvertedUnderline ? preferences.show_unconverted_underline
                                           : saved_preferences.show_unconverted_underline;
      const bool dashed = keep & kEditHiraganaUnderlinePattern
                              ? underlines.dashed_hiragana_underline
                              : saved_underlines.dashed_hiragana_underline;
      HiraganaLineStyle().SelectedIndex(!show_hiragana ? kHidden
                                        : dashed     ? kDashed
                                                     : kSolid);
      HiraganaUnderlineWeight().Value(
          keep & kEditHiraganaUnderlineLevel ? request.hiragana_underline_level
                                            : saved_.hiragana_underline_level);
      OtherUnderlineWeight().Value(
          keep & kEditOtherUnderlineLevel ? request.other_underline_level
                                         : saved_.other_underline_level);
      EmphasizeConversionTarget().IsOn(
          keep & kEditConversionTargetEmphasis
              ? underlines.emphasize_conversion_target
              : saved_underlines.emphasize_conversion_target);
      PreeditUnderlines().IsOn(
          keep & kEditPreeditUnderlines ? preferences.show_preedit_underlines
                                        : saved_preferences.show_preedit_underlines);
      const uint32_t enabled_modes = keep & kEditEnabledInputModes
                                         ? edit.enabled_input_modes
                                         : snapshot.enabled_input_modes;
      const auto modes = InputModeOptions();
      for (int i = 0; i < mozc::config::kSumiInputModeCount; ++i) {
        modes[i].IsOn(
            mozc::config::IsSumiInputModeEnabled(enabled_modes, i));
      }
      updating_controls_ = false;
      if (conflict || (other_change && keep != 0)) {
        save_needs_retry_ = CoreEdit(GetEdit()).fields != 0;
        StatusText().Text(
            save_needs_retry_
                ? L"別の操作で設定が変更されました。内容を確認して保存を再試行してください。"
                : L"最新の設定を読み込みました。");
      } else if (saved) {
        StatusText().Text(L"変更を保存しました。");
      } else if (save_needs_retry_ && keep != 0) {
        StatusText().Text(L"接続が回復しました。保存を再試行してください。");
      } else if (!was_connected || other_change) {
        StatusText().Text(L"変更は自動的に保存されます。");
      }
      break;
    }
    case kSettingsWriteFailed:
      StatusText().Text(
          L"設定をディスクに保存できませんでした。未保存の変更を保持しています。");
      break;
    case kSettingsInvalidEdit:
      StatusText().Text(
          L"設定を適用できません。Sumi 本体と設定アプリが同じ版か確認してください。");
      break;
    default:
      connected_ = false;
      StatusText().Text(
          L"現在の設定を確認できません。自動で接続をやり直します。");
      break;
  }
  RefreshRetryTimer();
  RefreshControls();
}

}  // namespace winrt::SumiSettings::implementation
