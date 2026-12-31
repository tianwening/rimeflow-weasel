#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "RimeFlowSettingsTheme.h"
#include "UIStyleSettings.h"

namespace rimeflow {
namespace settings {

struct AppearanceSnapshot {
  AppearanceMode mode = AppearanceMode::System;
  ThemeCatalog catalog;
  std::string theme_id;
  std::string theme_light_scheme_id;
  std::string theme_dark_scheme_id;
  std::string configured_light_scheme_id;
  std::string configured_dark_scheme_id;
  bool independent_dark = false;
  std::map<std::string, std::string> style_values;
  int page_size = 5;
};

bool EnsureUserConfigFile(const wchar_t* file_name, std::string& error);
ThemeStore CreateSettingsThemeStore();

void LoadStyleValues(UIStyleSettings& style,
                     std::map<std::string, std::string>& values);
bool ApplyStyleKeyValue(UIStyleSettings& style,
                        const std::string& key,
                        const std::string& value,
                        std::string& error);
std::map<std::string, std::string> LoadDefaultAppearanceStyleValues();

bool ReconcileUserThemes(
    UIStyleSettings& style,
    const std::vector<ThemeRecord>& remaining_user_themes,
    const ThemeRecord* fallback,
    const std::string& dark_scheme_override,
    bool has_dark_override,
    const std::vector<std::string>& removed_scheme_ids,
    std::string& error);

class AppearanceSession {
 public:
  AppearanceSession();
  ~AppearanceSession();

  bool Initialize(std::string& error);
  bool Reload(std::string& error);
  bool IsReady() const;

  const AppearanceSnapshot& snapshot() const { return snapshot_; }
  AppearanceSnapshot& mutable_snapshot() { return snapshot_; }
  UIStyleSettings* style_settings() { return style_.get(); }
  ThemeStore& store() { return store_; }

  bool ApplyDraft(const AppearanceSnapshot& draft, std::string& error);
  bool RegisterUserThemes(std::string& error);
  bool ReconcileAfterBatchDelete(
      const std::vector<ThemeRecord>& remaining_user_themes,
      const ThemeRecord* fallback,
      const std::string& dark_scheme_override,
      bool has_dark_override,
      const std::vector<std::string>& removed_scheme_ids,
      std::string& error);
  bool LoadDefaults(AppearanceSnapshot& out, std::string& error);

 private:
  bool BuildSnapshot(UIStyleSettings& style,
                     const ThemeCatalog& catalog,
                     AppearanceSnapshot& out,
                     std::string& error) const;
  void AppendExternalSchemes(UIStyleSettings& style, ThemeCatalog& catalog) const;
  bool ResolveTheme(UIStyleSettings& style,
                    ThemeCatalog& catalog,
                    const std::string& theme_id,
                    ThemeRecord& out,
                    std::string& error) const;

  ThemeStore store_;
  std::unique_ptr<UIStyleSettings> style_;
  AppearanceSnapshot snapshot_;
};

bool LoadDefaultPageSize(int& value, std::string& error);
bool SaveDefaultPageSize(int value, std::string& error);
bool RunDeployment(std::string& error);

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
