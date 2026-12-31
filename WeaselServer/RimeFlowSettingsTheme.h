#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rimeflow {
namespace settings {

enum class AppearanceMode {
  System,
  Light,
  Dark,
};

enum class ThemeOrigin {
  BuiltIn,
  User,
  ProtectedExternal,
};

struct ThemeScheme {
  std::map<std::string, std::string> values;
};

struct ThemeRecord {
  std::string identifier;
  std::string title;
  std::string detail;
  ThemeOrigin origin = ThemeOrigin::BuiltIn;
  bool is_default = false;
  std::string light_scheme_id;
  std::string dark_scheme_id;
  std::string file_name;
  ThemeScheme light;
  ThemeScheme dark;

  bool is_user() const { return origin == ThemeOrigin::User; }
  bool is_protected() const { return !is_user(); }
};

struct ThemeCatalog {
  std::vector<ThemeRecord> themes;
  std::vector<std::pair<std::string, std::string>> issues;

  const ThemeRecord* Find(const std::string& identifier) const {
    for (const auto& theme : themes) {
      if (theme.identifier == identifier) {
        return &theme;
      }
    }
    return nullptr;
  }

  std::vector<ThemeRecord> UserThemes() const {
    std::vector<ThemeRecord> result;
    for (const auto& theme : themes) {
      if (theme.is_user()) {
        result.push_back(theme);
      }
    }
    return result;
  }

  const ThemeRecord* DefaultBuiltIn() const {
    for (const auto& theme : themes) {
      if (theme.is_default && theme.is_protected()) {
        return &theme;
      }
    }
    for (const auto& theme : themes) {
      if (theme.is_protected()) {
        return &theme;
      }
    }
    return nullptr;
  }
};

struct BuiltInScheme {
  std::string id;
  std::string title;
  ThemeScheme scheme;
  bool is_default = false;
};

using BuiltInSchemeLoader =
    std::function<std::vector<BuiltInScheme>(std::string& error)>;

struct ThemeFileIdentity {
  uint64_t volume_serial = 0;
  uint64_t file_index = 0;
  uint64_t size = 0;
  uint64_t last_write_time = 0;
  uint64_t change_time = 0;
  uint32_t attributes = 0;
  std::string sha256;

  bool operator==(const ThemeFileIdentity& other) const {
    return volume_serial == other.volume_serial &&
           file_index == other.file_index && size == other.size &&
           last_write_time == other.last_write_time &&
           change_time == other.change_time &&
           attributes == other.attributes && sha256 == other.sha256;
  }
};

struct ThemeDeleteTarget {
  ThemeRecord theme;
  ThemeFileIdentity identity;
};

struct ThemeDeleteFailure {
  std::string identifier;
  std::string title;
  std::string reason;
};

struct ThemeBatchDeleteResult {
  std::vector<ThemeRecord> deleted;
  std::vector<ThemeDeleteFailure> failures;
  bool has_fallback = false;
  ThemeRecord fallback;
  bool dark_reference_followed_current = false;
  bool configuration_updated = false;
  std::string configuration_error;
  bool reload_failed = false;
  bool requires_refresh = false;
};

struct ThemeColor {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;
};

struct ThemePalette {
  ThemeColor back;
  ThemeColor text;
  ThemeColor border;
  ThemeColor shadow;
  ThemeColor candidate_back;
  ThemeColor candidate_text;
  ThemeColor candidate_border;
  ThemeColor candidate_shadow;
  ThemeColor label;
  ThemeColor comment;
  ThemeColor hilited_back;
  ThemeColor hilited_text;
  ThemeColor hilited_candidate_back;
  ThemeColor hilited_candidate_text;
  ThemeColor hilited_label;
  ThemeColor hilited_comment;
  ThemeColor hilited_mark;
};

struct ThemeParseResult {
  std::string title;
  ThemeScheme light;
  ThemeScheme dark;
};

using ThemeReconcileHandler = std::function<bool(
    const std::vector<ThemeRecord>& remaining_user_themes,
    const ThemeRecord* fallback,
    const std::string& dark_scheme_override,
    bool has_dark_override,
    const std::vector<std::string>& removed_scheme_ids,
    std::string& error)>;

bool ParseThemeYaml(const std::string& text,
                    const std::string& fallback_title,
                    ThemeParseResult& out,
                    std::string& error);

std::string RenderThemeYaml(const std::string& title,
                            const ThemeScheme& light,
                            const ThemeScheme& dark);

bool UpdateThemeYaml(const std::string& text,
                     const std::string& title,
                     const std::map<std::string, std::string>& light_updates,
                     const std::map<std::string, std::string>& dark_updates,
                     std::string& out,
                     std::string& error);

bool ParseBuiltInWeaselYaml(const std::string& text,
                            std::vector<BuiltInScheme>& schemes,
                            std::string& error);

bool ParseThemeColor(const std::string& value,
                     const std::string& color_format,
                     ThemeColor& out);

ThemeColor ThemeColorFromRgba(uint32_t rgba);
std::string NormalizeThemeColor(const std::string& value,
                                const std::string& color_format,
                                bool* valid = nullptr);
ThemePalette ResolveThemePalette(const ThemeScheme& scheme);

class ThemeStore {
 public:
  explicit ThemeStore(BuiltInSchemeLoader loader = {});

  const std::filesystem::path& user_directory() const {
    return user_directory_;
  }
  const std::filesystem::path& themes_directory() const {
    return themes_directory_;
  }
  const std::filesystem::path& config_path() const { return config_path_; }

  ThemeCatalog LoadCatalog() const;

  bool PrepareThemesDirectory(std::filesystem::path& out,
                              std::string& error) const;

  bool CreateTheme(const ThemeRecord* source,
                   const std::string& title,
                   const ThemeScheme* blank_light,
                   const ThemeScheme* blank_dark,
                   ThemeRecord& out,
                   std::string& error) const;

  // Creates a new user theme from |source| with explicit light/dark field
  // updates applied on top. User sources keep every unknown YAML field;
  // built-in sources copy the full scheme and override the listed keys.
  bool CreateThemeFromEdits(
      const ThemeRecord* source,
      const std::string& title,
      const std::map<std::string, std::string>& light_updates,
      const std::map<std::string, std::string>& dark_updates,
      ThemeRecord& out,
      std::string& error) const;

  bool SaveUserTheme(const ThemeRecord& theme,
                     const std::string& title,
                     const std::map<std::string, std::string>& light_updates,
                     const std::map<std::string, std::string>& dark_updates,
                     ThemeRecord& out,
                     std::string& error) const;

  bool CaptureUserThemeIdentity(const ThemeRecord& theme,
                                ThemeFileIdentity& out,
                                std::string& error) const;

  bool DeleteUserTheme(const ThemeRecord& theme,
                       const ThemeFileIdentity& expected,
                       std::string& error) const;

  bool ValidateManagedConfigurationWritable(std::string& error) const;

  // Quarantines files first, reconciles the Rime configuration once, and
  // only unlinks after the configuration commit. A configuration failure
  // restores every quarantined file before returning.
  ThemeBatchDeleteResult ExecuteBatchDelete(
      const std::vector<ThemeDeleteTarget>& targets,
      const std::string& applied_light_scheme_id,
      const std::string& applied_dark_scheme_id,
      const std::string& preview_theme_id,
      const ThemeReconcileHandler& reconcile,
      const std::function<bool()>& reload) const;

 private:
  static std::string SchemeToken(const std::string& file_name);
  bool ReadThemeFile(const std::filesystem::path& path,
                     std::string& text,
                     std::string& error) const;
  bool ValidateThemePath(const std::string& file_name,
                         std::filesystem::path& out,
                         std::string& error) const;
  bool WriteThemeFileAtomic(const std::filesystem::path& path,
                            const std::string& text,
                            std::string& error) const;
  std::string UniqueThemeStem(const std::string& title) const;

  std::filesystem::path user_directory_;
  std::filesystem::path themes_directory_;
  std::filesystem::path config_path_;
  BuiltInSchemeLoader builtin_loader_;
};

std::filesystem::path SettingsUserDataPath();
std::filesystem::path SettingsSharedDataPath();
std::string PathToUtf8(const std::filesystem::path& path);
std::wstring Utf8ToWide(const std::string& value);
std::string WideToUtf8(const std::wstring& value);
uint64_t NowUnixMillis();

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
