// Sumi-specific code. See LICENSE-SUMI.md.
#pragma once

#include "App.xaml.g.h"

namespace winrt::SumiSettings::implementation {

struct App : AppT<App> {
  App();
  void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);

 private:
  const bool check_window_;
  handle preview_job_;
  Microsoft::UI::Xaml::Window window_{nullptr};
};

}  // namespace winrt::SumiSettings::implementation
