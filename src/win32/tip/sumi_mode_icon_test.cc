// Sumi-specific code. See LICENSE-SUMI.md.
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <wil/com.h>
#include <wil/resource.h>

#include "base/config_file_stream.h"
#include "config/config_handler.h"
#include "config/sumi_font_catalog.h"
#include "protocol/config.pb.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"
#include "win32/base/text_icon.h"
#include "win32/tip/tip_dll_module.h"
#include "win32/tip/tip_lang_bar_callback.h"
#include "win32/tip/tip_lang_bar_menu.h"
#include "win32/tip/tip_resource.h"

namespace mozc::win32 {
template <>
bool IsIIDOf<tsf::TipLangBarCallback>(REFIID) {
  // The internal callback has no COM interface ID.
  return false;
}
}  // namespace mozc::win32

namespace mozc::win32::tsf {
namespace {

struct IconMask {
  int width;
  int height;
  std::vector<uint8_t> alpha;
};

IconMask ReadIconMask(HICON icon) {
  ICONINFO info = {};
  if (!::GetIconInfo(icon, &info)) {
    return {};
  }
  const wil::unique_hbitmap mask(info.hbmMask);
  const wil::unique_hbitmap color(info.hbmColor);
  BITMAP bitmap = {};
  if (!mask || !color ||
      ::GetObjectW(color.get(), sizeof(bitmap), &bitmap) == 0) {
    return {};
  }
  BITMAPINFO dib = {};
  dib.bmiHeader.biSize = sizeof(dib.bmiHeader);
  dib.bmiHeader.biWidth = bitmap.bmWidth;
  dib.bmiHeader.biHeight = -bitmap.bmHeight;
  dib.bmiHeader.biPlanes = 1;
  dib.bmiHeader.biBitCount = 32;
  const wil::unique_hdc dc(::CreateCompatibleDC(nullptr));
  std::vector<uint32_t> pixels(bitmap.bmWidth * bitmap.bmHeight);
  if (!dc || ::GetDIBits(dc.get(), color.get(), 0, bitmap.bmHeight,
                         pixels.data(), &dib, DIB_RGB_COLORS) !=
                 bitmap.bmHeight) {
    return {};
  }
  IconMask result{bitmap.bmWidth, bitmap.bmHeight, {}};
  for (const uint32_t pixel : pixels) {
    result.alpha.push_back(pixel >> 24);
  }
  return result;
}

RECT GetInkBounds(const IconMask& icon) {
  RECT ink{};
  for (LONG y = 0; y < icon.height; ++y) {
    for (LONG x = 0; x < icon.width; ++x) {
      if (icon.alpha[y * icon.width + x] != 0) {
        const RECT pixel{x, y, x + 1, y + 1};
        ::UnionRect(&ink, &ink, &pixel);
      }
    }
  }
  return ink;
}

class SumiModeIconTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    TipDllModule::set_module_handle(::GetModuleHandleW(nullptr));
  }
  void TearDown() override { TipDllModule::set_module_handle(nullptr); }
};

class RecordingMenu : public TipComImplements<ITfMenu> {
 public:
  struct Item {
    UINT id;
    DWORD flags;
    std::wstring label;
  };
  STDMETHODIMP AddMenuItem(UINT id, DWORD flags, HBITMAP, HBITMAP,
                           const WCHAR* text, ULONG length,
                           ITfMenu** child) override {
    items.push_back({id, flags, std::wstring(text, length)});
    if (child != nullptr) {
      submenu = MakeComPtr<RecordingMenu>();
      *child = submenu.get();
      (*child)->AddRef();
    }
    return S_OK;
  }
  std::vector<Item> items;
  wil::com_ptr_nothrow<RecordingMenu> submenu;
};

class RecordingCallback : public TipComImplements<TipLangBarCallback> {
 public:
  bool CanSelectMenuItem(ItemId id) const override {
    return !disabled.contains(id);
  }
  STDMETHODIMP OnMenuSelect(ItemId id) override {
    selected = id;
    return S_OK;
  }
  STDMETHODIMP OnItemClick(const wchar_t*) override { return S_OK; }
  ItemId selected = kCancel;
  std::set<ItemId> disabled;
};

class TestLangBarButton : public TipLangBarToggleButton {
 public:
  using TipLangBarToggleButton::PopulateContextMenu;
  using TipLangBarToggleButton::TipLangBarToggleButton;
};

TEST_F(SumiModeIconTest, PackagedFontWeightsAppearInTaskbarGlyph) {
  if (!::GetEnvironmentVariableW(L"SUMI_CHECK_PACKAGED_FONTS", nullptr, 0)) {
    GTEST_SKIP() << "Requires the MSI's fonts directory beside the test EXE.";
  }
  constexpr TipLangBarMenuItem kDisabled = {0, 0, IDS_DISABLED, 0, IDI_DISABLED};
  constexpr TipLangBarMenuItem kHiragana = {0, 1, IDS_HIRAGANA, 0, IDI_HIRAGANA};
  TipLangBarToggleButton button(nullptr, GUID{}, false, true);
  ASSERT_EQ(button.Init(TipDllModule::module_handle(), IDS_INPUTMODE, &kHiragana,
                        1, kDisabled), S_OK);
  for (const auto id : {config::Config::WINDOWS_IME_MODE_FONT_ZEN_KAKU_GOTHIC_NEW,
                        config::Config::WINDOWS_IME_MODE_FONT_ZEN_KAKU_GOTHIC_ANTIQUE,
                        config::Config::WINDOWS_IME_MODE_FONT_BIZ_UD_GOTHIC}) {
    std::set<std::vector<uint8_t>> seen;
    for (uint32_t weight = 300; weight <= 900; weight += 100) {
      if (!config::IsSumiTypefaceValid(id, weight)) {
        continue;
      }
      SCOPED_TRACE(::testing::Message() << id << ", " << weight);
      config::Config preferences;
      preferences.set_windows_ime_mode_font(id);
      preferences.set_windows_ime_mode_font_weight(weight);
      ASSERT_TRUE(config::ConfigHandler::SetConfig(preferences));
      button.ReloadModeIconAppearance();
      wil::unique_hicon icon;
      ASSERT_EQ(button.GetIcon(icon.put()), S_OK);
      auto mask = ReadIconMask(icon.get());
      ASSERT_FALSE(mask.alpha.empty());
      EXPECT_TRUE(seen.insert(std::move(mask.alpha)).second);
    }
  }
}

TEST_F(SumiModeIconTest, HalfAsciiMenuOffersConversionAndPassThroughAsChildren) {
  const HINSTANCE module = TipDllModule::module_handle();
  constexpr TipLangBarMenuItem kDisabled = {0, 0, IDS_DISABLED, 0, IDI_DISABLED};
  constexpr TipLangBarMenuItem kMenu[] = {
      {0, TipLangBarCallback::kHalfAlphanumericGroup, IDS_HALF_ALPHANUMERIC,
       0, 0, 2},
      {0, TipLangBarCallback::kHalfAlphanumeric, IDS_SUMI_ASCII_CONVERT, 0,
       IDI_HALF_ALPHANUMERIC},
      {TF_LBMENUF_RADIOCHECKED, TipLangBarCallback::kDirect,
       IDS_SUMI_ASCII_PASSTHROUGH, 0, IDI_DIRECT},
      {0, TipLangBarCallback::kProperty, IDS_PROPERTY, 0, IDI_PROPERTY},
  };
  const auto callback = MakeComPtr<RecordingCallback>();
  TestLangBarButton button(callback.get(), GUID{}, /*is_menu=*/true,
                          /*show_in_tray=*/true);
  ASSERT_EQ(button.Init(module, IDS_INPUTMODE, kMenu, std::size(kMenu), kDisabled),
            S_OK);

  // Build the same Win32 menu the taskbar uses without displaying it.
  callback->disabled = {TipLangBarCallback::kHalfAlphanumeric};
  wil::unique_hmenu popup(::CreatePopupMenu());
  ASSERT_TRUE(popup);
  ASSERT_EQ(button.PopulateContextMenu(popup.get()), S_OK);
  EXPECT_EQ(::GetMenuItemCount(popup.get()), 2);
  const HMENU child = ::GetSubMenu(popup.get(), 0);
  ASSERT_NE(child, nullptr);
  ASSERT_EQ(::GetMenuItemCount(child), 2);
  EXPECT_EQ(::GetMenuItemID(child, 0), TipLangBarCallback::kHalfAlphanumeric);
  EXPECT_EQ(::GetMenuItemID(child, 1), TipLangBarCallback::kDirect);
  EXPECT_EQ(::GetMenuState(child, 0, MF_BYPOSITION) & MF_GRAYED, MF_GRAYED);
  EXPECT_EQ(::GetMenuState(child, 1, MF_BYPOSITION) & MF_CHECKED, MF_CHECKED);

  // TSF's language-bar menu uses the same rows with their original indices.
  const auto menu = MakeComPtr<RecordingMenu>();
  ASSERT_EQ(button.InitMenu(menu.get()), S_OK);
  ASSERT_EQ(menu->items.size(), 2);
  EXPECT_TRUE(menu->items.front().flags & TF_LBMENUF_SUBMENU);
  ASSERT_TRUE(menu->submenu);
  ASSERT_EQ(menu->submenu->items.size(), 2);
  EXPECT_FALSE(menu->submenu->items[0].label.empty());
  EXPECT_FALSE(menu->submenu->items[1].label.empty());
  EXPECT_TRUE(menu->submenu->items[0].flags & TF_LBMENUF_GRAYED);
  EXPECT_TRUE(menu->submenu->items[1].flags & TF_LBMENUF_RADIOCHECKED);
  callback->disabled.clear();
  EXPECT_EQ(button.OnMenuSelect(menu->items[0].id), S_OK);
  EXPECT_EQ(callback->selected, TipLangBarCallback::kCancel);
  EXPECT_EQ(button.OnMenuSelect(menu->submenu->items[0].id), S_OK);
  EXPECT_EQ(callback->selected, TipLangBarCallback::kHalfAlphanumeric);
  EXPECT_EQ(button.OnMenuSelect(menu->submenu->items[1].id), S_OK);
  EXPECT_EQ(callback->selected, TipLangBarCallback::kDirect);

  callback->disabled = {TipLangBarCallback::kHalfAlphanumericGroup,
                        TipLangBarCallback::kHalfAlphanumeric,
                        TipLangBarCallback::kDirect};
  wil::unique_hmenu disabled_popup(::CreatePopupMenu());
  ASSERT_EQ(button.PopulateContextMenu(disabled_popup.get()), S_OK);
  EXPECT_EQ(::GetMenuState(disabled_popup.get(), 0, MF_BYPOSITION) & MF_GRAYED,
            MF_GRAYED);
  const auto disabled_menu = MakeComPtr<RecordingMenu>();
  ASSERT_EQ(button.InitMenu(disabled_menu.get()), S_OK);
  EXPECT_TRUE(disabled_menu->items.front().flags & TF_LBMENUF_GRAYED);
}

TEST_F(SumiModeIconTest, TaskbarDefaultsToYuGothicMediumAndKeepsPrivacyBadge) {
  ASSERT_TRUE(config::ConfigHandler::SetConfig(config::Config()));
  const HINSTANCE module = TipDllModule::module_handle();
  constexpr TipLangBarMenuItem kDisabled = {0, 0, IDS_DISABLED, 0, IDI_DISABLED};
  constexpr struct {
    UINT mode;
    const char* glyph;
  } kCases[] = {{IDI_DIRECT, "A"},
                {IDI_HIRAGANA, "あ"},
                {IDI_FULL_KATAKANA, "ア"},
                {IDI_HALF_ALPHANUMERIC, "A"},
                {IDI_FULL_ALPHANUMERIC, "Ａ"},
                {IDI_HALF_KATAKANA, "_ｱ"}};
  for (const auto [mode, glyph] : kCases) {
    SCOPED_TRACE(mode);
    const TipLangBarMenuItem menu = {0, 1, IDS_INPUTMODE, 0, mode};
    TipLangBarToggleButton button(nullptr, GUID{}, /*is_menu=*/false,
                                  /*show_in_tray=*/true);
    ASSERT_EQ(button.Init(module, IDS_INPUTMODE, &menu, 1, kDisabled), S_OK);
    IconMask normal;
    for (const bool private_input : {false, true}) {
      button.SetPrivateInput(private_input);
      wil::unique_hicon icon;
      ASSERT_EQ(button.GetIcon(icon.put()), S_OK);
      const auto actual = ReadIconMask(icon.get());
      ASSERT_FALSE(actual.alpha.empty());
      const wil::unique_hicon expected(TextIcon::CreateAntialiasedIcon(
          actual.width, glyph, L"Yu Gothic Medium", RGB(0, 0, 0), private_input,
          /*size_percent=*/100, FW_MEDIUM));
      ASSERT_TRUE(expected);
      EXPECT_EQ(actual.alpha, ReadIconMask(expected.get()).alpha);
      EXPECT_EQ(actual.width, actual.height);
      EXPECT_TRUE(std::any_of(actual.alpha.begin(), actual.alpha.end(),
                              [](uint8_t a) { return a > 0 && a < 255; }));
      if (private_input) {
        EXPECT_NE(actual.alpha, normal.alpha);
      } else {
        normal = actual;
      }
    }
  }
}

TEST_F(SumiModeIconTest, HalfWidthFallbackUsesTheSameAAsDirectInput) {
  for (const auto [half, direct] : {
           std::pair{IDI_HALF_ALPHANUMERIC, IDI_DIRECT},
           std::pair{IDI_HALF_ALPHANUMERIC_PRIVATE, IDI_DIRECT_PRIVATE}}) {
    const auto load = [](int id) {
      return wil::unique_hicon(static_cast<HICON>(::LoadImageW(
          TipDllModule::module_handle(), MAKEINTRESOURCEW(id), IMAGE_ICON,
          32, 32, 0)));
    };
    const auto half_icon = load(half);
    const auto direct_icon = load(direct);
    ASSERT_TRUE(half_icon);
    ASSERT_TRUE(direct_icon);
    const auto mask = ReadIconMask(half_icon.get());
    ASSERT_FALSE(mask.alpha.empty());
    EXPECT_EQ(mask.alpha, ReadIconMask(direct_icon.get()).alpha);
  }
}

TEST_F(SumiModeIconTest, IconRequestUsesSavedFontWithoutNotification) {
  using config::Config;
  using config::ConfigHandler;
  ASSERT_TRUE(ConfigHandler::SetConfig(Config()));
  const TipLangBarMenuItem menu = {0, 1, IDS_HIRAGANA, 0, IDI_HIRAGANA};
  constexpr TipLangBarMenuItem kDisabled = {0, 0, IDS_DISABLED, 0, IDI_DISABLED};
  TipLangBarToggleButton button(nullptr, GUID{}, /*is_menu=*/false,
                                /*show_in_tray=*/true);
  ASSERT_EQ(button.Init(TipDllModule::module_handle(), IDS_INPUTMODE, &menu, 1,
                        kDisabled),
            S_OK);
  wil::unique_hicon original;
  ASSERT_EQ(button.GetIcon(original.put()), S_OK);

  Config config = ConfigHandler::GetCopiedConfig();
  config.set_windows_ime_mode_font(Config::WINDOWS_IME_MODE_FONT_MEIRYO);
  // Simulate a Save by the server, leaving this host's cached Config stale.
  ASSERT_TRUE(ConfigFileStream::AtomicUpdate(
      ConfigHandler::GetConfigFileNameForTesting(), config.SerializeAsString()));
  ASSERT_EQ(ConfigHandler::GetSharedConfig()->windows_ime_mode_font(),
            Config::WINDOWS_IME_MODE_FONT_YU_GOTHIC);

  wil::unique_hicon current;
  ASSERT_EQ(button.GetIcon(current.put()), S_OK);
  const auto actual = ReadIconMask(current.get());
  const wil::unique_hicon expected(TextIcon::CreateAntialiasedIcon(
      actual.width, "あ", L"Meiryo", RGB(0, 0, 0), false));
  ASSERT_TRUE(expected);
  EXPECT_EQ(actual.alpha, ReadIconMask(expected.get()).alpha);
  EXPECT_NE(actual.alpha, ReadIconMask(original.get()).alpha);
}

TEST_F(SumiModeIconTest, MediumGlyphsFillDpiScaledIconAndKeepClearance) {
  for (const int size : {16, 32, 48}) {
    SCOPED_TRACE(size);
    for (const char* glyph : {"A", "あ"}) {
      SCOPED_TRACE(glyph);
      const wil::unique_hicon light(TextIcon::CreateAntialiasedIcon(
          size, glyph, L"Yu Gothic UI Light", RGB(255, 255, 255),
          /*privacy_shield=*/false, /*size_percent=*/100, FW_LIGHT));
      const wil::unique_hicon medium(TextIcon::CreateAntialiasedIcon(
          size, glyph, L"Yu Gothic Medium", RGB(255, 255, 255),
          /*privacy_shield=*/false, /*size_percent=*/100, FW_MEDIUM));
      ASSERT_TRUE(light);
      ASSERT_TRUE(medium);
      const auto actual = ReadIconMask(medium.get());
      const auto lighter = ReadIconMask(light.get());
      ASSERT_FALSE(actual.alpha.empty());
      ASSERT_FALSE(lighter.alpha.empty());
      const RECT ink = GetInkBounds(actual);
      const LONG height = ink.bottom - ink.top;
      EXPECT_GE(height, size * 9 / 10);
      EXPECT_LE(height, size);
      EXPECT_NEAR(ink.top + ink.bottom, size, 1);
      EXPECT_NEAR(ink.left + ink.right, size, 1);
      EXPECT_LT(std::accumulate(lighter.alpha.begin(), lighter.alpha.end(), 0),
                std::accumulate(actual.alpha.begin(), actual.alpha.end(), 0));
      if (size == 32) {
        RecordProperty(*glyph == 'A' ? "ascii_ink_height_at_200_percent"
                                     : "kana_ink_height_at_200_percent",
                       height);
      }
    }
  }
}

TEST_F(SumiModeIconTest, ResizesGlyphWithoutChangingTaskbarIconBounds) {
  using config::Config;
  using config::ConfigHandler;
  ASSERT_TRUE(ConfigHandler::SetConfig(Config()));
  constexpr TipLangBarMenuItem menu = {0, 1, IDS_HIRAGANA, 0, IDI_HIRAGANA};
  constexpr TipLangBarMenuItem disabled = {0, 0, IDS_DISABLED, 0, IDI_DISABLED};
  TipLangBarToggleButton button(nullptr, GUID{}, /*is_menu=*/false,
                                /*show_in_tray=*/true);
  ASSERT_EQ(button.Init(TipDllModule::module_handle(), IDS_INPUTMODE, &menu, 1,
                        disabled),
            S_OK);
  IconMask previous{};
  size_t previous_ink = 0;
  for (const uint32_t percent : {75u, 100u, 125u}) {
    Config config = ConfigHandler::GetCopiedConfig();
    config.set_windows_ime_mode_size_percent(percent);
    ASSERT_TRUE(ConfigHandler::SetConfig(config));
    button.ReloadModeIconAppearance();
    wil::unique_hicon icon;
    ASSERT_EQ(button.GetIcon(icon.put()), S_OK);
    auto actual = ReadIconMask(icon.get());
    const size_t ink = std::count_if(actual.alpha.begin(), actual.alpha.end(),
                                     [](uint8_t a) { return a != 0; });
    EXPECT_GT(ink, previous_ink);
    previous_ink = ink;
    if (!previous.alpha.empty()) {
      EXPECT_EQ(previous.width, actual.width);
      EXPECT_EQ(previous.height, actual.height);
    }
    previous = std::move(actual);
  }
}

}  // namespace
}  // namespace mozc::win32::tsf
