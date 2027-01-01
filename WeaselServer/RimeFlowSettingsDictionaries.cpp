#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSettingsInternal.h"

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <string>
#include <thread>
#include <vector>

#include <shellapi.h>
#include <WeaselUtility.h>

namespace rimeflow {
namespace settings {

namespace {

std::wstring LowercaseWide(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value;
}

bool ContainsInsensitive(const std::string& haystack,
                         const std::wstring& lowered_query) {
  if (lowered_query.empty()) {
    return true;
  }
  const std::wstring wide = LowercaseWide(ui::Widen(haystack));
  return wide.find(lowered_query) != std::wstring::npos;
}

bool GroupMatches(const dictionary::CatalogGroup& group,
                  const std::wstring& query) {
  return query.empty() || ContainsInsensitive(group.title, query) ||
         ContainsInsensitive(group.description, query) ||
         ContainsInsensitive(group.source, query) ||
         ContainsInsensitive(group.version, query) ||
         ContainsInsensitive(group.license, query);
}

bool ItemMatches(const dictionary::CatalogItem& item,
                 const std::wstring& query) {
  return query.empty() || ContainsInsensitive(item.title, query) ||
         ContainsInsensitive(item.description, query) ||
         ContainsInsensitive(item.id, query) ||
         ContainsInsensitive(item.path, query) ||
         ContainsInsensitive(item.import_name, query);
}

std::wstring FormatBytes(int64_t bytes) {
  if (bytes <= 0) {
    return L"大小未知";
  }
  wchar_t buffer[64] = {};
  if (bytes >= 1024LL * 1024LL) {
    std::swprintf(buffer, _countof(buffer), L"%.1f MB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else {
    std::swprintf(buffer, _countof(buffer), L"%.1f KB",
                  static_cast<double>(bytes) / 1024.0);
  }
  return buffer;
}

int TriState(const std::set<std::string>& ids,
             const std::set<std::string>& enabled) {
  if (ids.empty()) {
    return 0;
  }
  int count = 0;
  for (const auto& id : ids) {
    if (enabled.count(id)) {
      ++count;
    }
  }
  if (count == 0) {
    return 0;
  }
  return count == static_cast<int>(ids.size()) ? 1 : 2;
}

int EnabledCount(const std::set<std::string>& ids,
                 const std::set<std::string>& enabled) {
  int count = 0;
  for (const auto& id : ids) {
    if (enabled.count(id)) {
      ++count;
    }
  }
  return count;
}

int64_t TotalSize(const std::set<std::string>& ids,
                  const dictionary::Catalog& catalog) {
  int64_t total = 0;
  for (const auto& id : ids) {
    const dictionary::CatalogItem* item = catalog.FindItem(id);
    if (item) {
      total += item->size_bytes;
    }
  }
  return total;
}

std::wstring SelectedCountText(bool english, int selected, int total) {
  return (english ? L"Selected " : L"已选 ") +
         std::to_wstring(selected) + L"/" + std::to_wstring(total);
}

COLORREF BlendColor(COLORREF base, COLORREF tint, int percent) {
  const int inverse = 100 - percent;
  return RGB((GetRValue(base) * inverse + GetRValue(tint) * percent) / 100,
             (GetGValue(base) * inverse + GetGValue(tint) * percent) / 100,
             (GetBValue(base) * inverse + GetBValue(tint) * percent) / 100);
}

struct VisibleSection {
  const dictionary::CatalogSection* section = nullptr;
  std::vector<const dictionary::CatalogItem*> items;
};

struct VisibleGroup {
  const dictionary::CatalogGroup* group = nullptr;
  std::vector<VisibleSection> sections;
};

std::vector<VisibleGroup> BuildVisibleGroups(
    const dictionary::Catalog& catalog,
    const std::wstring& query) {
  std::vector<VisibleGroup> visible;
  for (const auto& group : catalog.groups) {
    const bool group_matches = GroupMatches(group, query);
    VisibleGroup row;
    row.group = &group;
    for (const auto& section : group.sections) {
      VisibleSection section_row;
      section_row.section = &section;
      for (const auto& id : section.item_ids) {
        const dictionary::CatalogItem* item = catalog.FindItem(id);
        if (!item) {
          continue;
        }
        if (query.empty() || group_matches || ItemMatches(*item, query)) {
          section_row.items.push_back(item);
        }
      }
      if (!section_row.items.empty()) {
        row.sections.push_back(std::move(section_row));
      }
    }
    if (!row.sections.empty()) {
      visible.push_back(std::move(row));
    }
  }
  return visible;
}

std::string SectionKey(const std::string& group_id,
                       const std::string& section_id) {
  return group_id + "/" + section_id;
}

}  // namespace

bool SettingsWindowImpl::EnsureDictionaries(bool reload) {
  if (dict_busy_ && !reload) {
    return dict_available_;
  }
  dict_error_.clear();
  if (dictionaries_initialized_ && !reload) {
    return dict_available_;
  }
  dictionaries_initialized_ = true;
  dictionary::ManagedDictionaryStore store;
  dictionary::Catalog catalog;
  std::string error;
  if (!store.LoadCatalog(catalog, error)) {
    dict_available_ = false;
    dict_error_ = error.empty() ? "无法读取内置词库目录" : error;
    return false;
  }
  dict_catalog_ = std::move(catalog);
  dict_enabled_.clear();
  store.LoadEnabled(dict_catalog_, dict_enabled_);
  dict_unmanaged_override_ = store.HasUnmanagedOverride();
  dict_available_ = true;
  if (!dict_expansion_initialized_) {
    for (const auto& group : dict_catalog_.groups) {
      if (group.default_expanded) {
        dict_expanded_groups_.insert(group.id);
      }
    }
    dict_expansion_initialized_ = true;
  }
  return true;
}

void SettingsWindowImpl::ToggleDictionaryScope(
    const std::set<std::string>& ids,
    bool enable) {
  if (dict_busy_ || !dict_available_ || dict_unmanaged_override_ ||
      ids.empty()) {
    return;
  }
  for (const auto& id : ids) {
    if (!dict_catalog_.FindItem(id)) {
      return;
    }
  }
  const std::set<std::string> updated =
      dictionary::ManagedDictionaryStore::ToggleScope(dict_enabled_, ids,
                                                      enable);
  if (updated == dict_enabled_) {
    return;
  }
  dict_enabled_ = updated;
  ApplyDictionariesAsync(updated);
}

void SettingsWindowImpl::SaveDictionarySelection() {
  if (!dict_available_ || dict_unmanaged_override_) {
    return;
  }
  ApplyDictionariesAsync(dict_enabled_);
}

void SettingsWindowImpl::ApplyDictionariesAsync(
    const std::set<std::string>& enabled) {
  if (dict_busy_) {
    return;
  }
  dict_busy_ = true;
  dict_status_ = "正在保存并重新部署词库…";
  dict_status_error_ = false;
  Relayout();

  const dictionary::Catalog catalog = dict_catalog_;
  SettingsWindowImpl* self = this;
  auto* result = new DictionaryApplyThreadResult();
  BeginBackgroundOperation();
  try {
    std::thread([self, catalog, enabled, result]() {
      dictionary::ManagedDictionaryStore store;
      std::string error;
      if (!store.Apply(catalog, enabled, error)) {
        result->ok = false;
        result->error = error;
      } else {
        result->ok = true;
        std::string deploy_error;
        if (!RunDeployment(deploy_error)) {
          result->deploy_failed = true;
          result->error = deploy_error.empty() ? "重新部署失败" : deploy_error;
        }
      }
      if (!PostSettingsAsyncResult(1, result)) {
        delete result;
      }
      self->EndBackgroundOperation();
    }).detach();
  } catch (...) {
    delete result;
    EndBackgroundOperation();
    throw;
  }
}

void SettingsWindowImpl::HandleDictionaryAsync(
    std::unique_ptr<DictionaryApplyThreadResult> result) {
  dict_busy_ = false;
  if (!result->ok) {
    dictionary::ManagedDictionaryStore store;
    std::set<std::string> enabled;
    store.LoadEnabled(dict_catalog_, enabled);
    dict_enabled_ = std::move(enabled);
    dict_unmanaged_override_ = store.HasUnmanagedOverride();
    dict_status_ = result->error.empty() ? "更新词库失败" : result->error;
    dict_status_error_ = true;
  } else if (result->deploy_failed) {
    dict_status_ =
        (result->error.empty() ? "词库已保存，但重新部署失败"
                               : "词库已保存，但重新部署失败：" + result->error);
    dict_status_error_ = true;
  } else {
    dict_status_ = "词库设置已保存并重新部署";
    dict_status_error_ = false;
  }
  if (!dict_busy_ && content_hwnd_) {
    Relayout();
  }
}

void SettingsWindowImpl::OpenDictionaryFolder() {
  dictionary::ManagedDictionaryStore store;
  const std::filesystem::path directory = store.user_directory();
  std::error_code ec;
  std::filesystem::create_directories(directory, ec);
  if (ec) {
    dict_status_ = "无法创建词库目录";
    dict_status_error_ = true;
    Relayout();
    return;
  }
  const std::wstring path = directory.wstring();
  if (reinterpret_cast<INT_PTR>(
          ShellExecuteW(hwnd_, L"explore", path.c_str(), nullptr, nullptr,
                        SW_SHOWNORMAL)) <= 32) {
    dict_status_ = "无法打开词库目录";
    dict_status_error_ = true;
    Relayout();
  }
}

void SettingsWindowImpl::BuildDictionariesPage(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const bool english = English();
  const int right = x + width;
  const COLORREF success_soft =
      BlendColor(colors.card, colors.success, 14);
  const auto badge = [this, &colors](RECT rect,
                                     const std::wstring& text,
                                     COLORREF foreground,
                                     COLORREF background) {
    Round(rect, (rect.bottom - rect.top) / 2, background, background, 1);
    Label(text, rect, 10, foreground,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  };

  int enabled_total = 0;
  int all_total = 0;
  int64_t total_bytes = 0;
  for (const auto& item : dict_catalog_.optional_items) {
    ++all_total;
    if (dict_enabled_.count(item.id) > 0) {
      ++enabled_total;
      if (item.size_bytes > 0) {
        total_bytes += item.size_bytes;
      }
    }
  }
  for (const auto& item : dict_catalog_.fixed_imports) {
    if (item.size_bytes > 0) {
      total_bytes += item.size_bytes;
    }
  }

  // Source summary card.
  const int hero_h = 80;
  Round({x, y, right, y + hero_h}, 12, colors.card, colors.hairline, 1);
  Round({x + 16, y + 22, x + 52, y + 58}, 10, colors.selected_fill,
        colors.selected_fill, 1);
  Fill({x + 25, y + 32, x + 29, y + 48}, colors.accent);
  Fill({x + 32, y + 28, x + 36, y + 48}, colors.accent);
  Fill({x + 39, y + 35, x + 43, y + 48}, colors.accent);
  Label(L"雾凇拼音", {x + 64, y + 14, x + 160, y + 36}, 14, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  const int source_badge_width = english ? 138 : 96;
  badge({x + 132, y + 15, x + 132 + source_badge_width, y + 35},
        Tr(L"Bundled with RimeFlow", L"随行云笺内置"), colors.accent,
        colors.selected_fill);
  std::wstring summary;
  if (!dict_available_) {
    summary = ui::Widen(
        dict_error_.empty() ? "无法读取内置词库目录" : dict_error_);
  } else if (english) {
    summary = L"Enabled " + std::to_wstring(enabled_total) + L" / " +
              std::to_wstring(all_total) + L" items · approx. " +
              FormatBytes(total_bytes);
  } else {
    summary = L"已启用 " + std::to_wstring(enabled_total) + L" / " +
              std::to_wstring(all_total) + L" 项 · 当前约 " +
              FormatBytes(total_bytes);
  }
  Label(summary, {x + 64, y + 43, right - 216, y + 63}, 12,
        dict_available_ ? colors.text : colors.destructive,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  Label(dict_unmanaged_override_
            ? Tr(L"Automatic management paused", L"自动管理已暂停")
            : Tr(L"Personal dictionaries untouched",
                 L"分组开关不会改动个人词库"),
        {right - 210, y + 43, right - 16, y + 63}, 11,
        dict_unmanaged_override_ ? colors.destructive : colors.secondary,
        DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  y += hero_h + 12;

  AddEdit("dict.search", Tr(L"Search dictionaries", L"搜索词库或领域"),
          dict_search_, {right - 260, 22, right, 52}, {}, false, false, true);

  if (!dict_available_) {
    const int error_h = 132;
    Round({x, y, right, y + error_h}, 12, colors.card, colors.destructive, 1);
    Label(ui::Widen(dict_error_.empty() ? "无法读取内置词库目录" : dict_error_),
          {x + 20, y + 22, right - 20, y + 60}, 13, colors.destructive,
          DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    AddButton("dict:retry", Tr(L"Retry", L"重试"),
              {right - 118, y + 80, right - 20, y + 112},
              WidgetStyle::Ghost, Tr(L"Retry", L"重试"));
    y += error_h + 12;
    return;
  }

  // Fixed base dictionary card.
  const int fixed_h = 64;
  Round({x, y, right, y + fixed_h}, 12, colors.card, colors.hairline, 1);
  Round({x + 14, y + 19, x + 40, y + 45}, 8, success_soft, success_soft, 1);
  const int lock_cx = x + 27;
  Round({lock_cx - 7, y + 31, lock_cx + 7, y + 40}, 2, colors.success,
        colors.success, 1);
  Fill({lock_cx - 6, y + 25, lock_cx - 4, y + 32}, colors.success);
  Fill({lock_cx + 4, y + 25, lock_cx + 6, y + 32}, colors.success);
  Fill({lock_cx - 6, y + 25, lock_cx + 6, y + 27}, colors.success);
  Label(Tr(L"Base vocabulary", L"基础字词"),
        {x + 50, y + 11, x + (english ? 154 : 112), y + 33}, 13, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  const int fixed_badge_x = x + (english ? 162 : 120);
  const int fixed_badge_width = english ? 84 : 76;
  badge({fixed_badge_x, y + 12, fixed_badge_x + fixed_badge_width, y + 32},
        Tr(L"Always on", L"始终启用"), colors.success, success_soft);
  Label(
      std::to_wstring(dict_catalog_.fixed_imports.size()) +
          Tr(L" fixed imports · not removed by extension switches",
             L" 项固定导入 · 不会被扩展词库开关移除"),
      {x + 50, y + 36, right - 16, y + 56}, 11, colors.secondary,
      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  y += fixed_h + 14;

  if (dict_unmanaged_override_) {
    Round({x, y, right, y + 54}, 10, colors.card, colors.hairline, 1);
    Label(Tr(L"Detected a hand-edited rime_ice.dict.yaml; automatic management is paused.",
             L"检测到手工维护的 rime_ice.dict.yaml，已暂停自动管理。原始文件不会被修改。"),
          {x + 14, y + 7, right - 14, y + 47}, 11, colors.destructive,
          DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
    y += 62;
  }

  const std::wstring query = LowercaseWide(dict_search_);
  const bool searching = !query.empty();
  const auto groups = BuildVisibleGroups(dict_catalog_, query);
  if (groups.empty()) {
    const int empty_h = 132;
    Round({x, y, right, y + empty_h}, 12, colors.card, colors.hairline, 1);
    Label(Tr(L"No matching dictionaries or categories",
             L"没有匹配的词库或领域"),
          {x + 16, y + 40, right - 16, y + 70}, 13, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    Label(Tr(L"Try another name, source, version or license.",
             L"请尝试其他名称、说明、来源、版本或许可证。"),
          {x + 20, y + 72, right - 20, y + 100}, 11, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    y += empty_h + 12;
    return;
  }

  const bool locked = dict_busy_ || dict_unmanaged_override_;
  for (const auto& visible : groups) {
    const dictionary::CatalogGroup& group = *visible.group;
    const bool group_expanded =
        searching || dict_expanded_groups_.count(group.id) > 0;

    struct SectionLayout {
      const VisibleSection* section = nullptr;
      bool expanded = false;
    };
    std::vector<SectionLayout> layouts;
    for (const auto& section : visible.sections) {
      const std::string key = SectionKey(group.id, section.section->id);
      const bool expanded =
          searching || dict_expanded_sections_.count(key) > 0;
      layouts.push_back({&section, expanded});
    }
    int panel_h = 0;
    if (group_expanded) {
      panel_h = 6;
      for (size_t index = 0; index < layouts.size(); ++index) {
        panel_h += 38;
        if (layouts[index].expanded) {
          panel_h += static_cast<int>(layouts[index].section->items.size()) *
                     62;
        }
        if (index + 1 < layouts.size()) {
          panel_h += 6;
        }
      }
      panel_h += 6;
    }
    const int header_h = 114;
    const int group_h = header_h + (group_expanded ? panel_h + 10 : 0);
    const int gy = y;
    Round({x, gy, right, gy + group_h}, 12, colors.card, colors.hairline, 1);

    AddButton("dict:expand:" + group.id,
              group_expanded ? Tr(L"Collapse group", L"折叠分组")
                             : Tr(L"Expand group", L"展开分组"),
              {x + 10, gy + 12, x + 34, gy + 36}, WidgetStyle::Link,
              group_expanded ? L"⌄" : L"›");

    const std::set<std::string> group_ids = group.ItemIds();
    AddTriRow("dict:group:" + group.id, ui::Widen(group.title),
              ui::Widen(group.description),
              {x + 36, gy + 8, right - 12, gy + 70},
              TriState(group_ids, dict_enabled_), locked,
              ui::Narrow(SelectedCountText(
                  english, EnabledCount(group_ids, dict_enabled_),
                  static_cast<int>(group_ids.size()))))
        .label_weight = FW_SEMIBOLD;

    Label(ui::Widen(group.version + " · " + group.source + " · " +
                    group.license),
          {x + 78, gy + 74, right - 16, gy + 90}, 11, colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    const std::wstring stats =
        std::to_wstring(group.sections.size()) +
        (english ? L" categories · " : L" 个分类 · ") +
        std::to_wstring(group_ids.size()) +
        (english ? L" items · " : L" 项 · ") +
        FormatBytes(TotalSize(group_ids, dict_catalog_));
    Label(stats, {x + 78, gy + 92, right - 16, gy + 108}, 11,
          colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (group_expanded) {
      const int panel_x = x + 54;
      const int panel_width = width - 66;
      Round({panel_x, gy + header_h, panel_x + panel_width,
             gy + header_h + panel_h},
            8, colors.preview_bg, colors.hairline, 1);
      int row_y = gy + header_h + 6;
      for (size_t section_index = 0; section_index < layouts.size();
           ++section_index) {
        const auto& layout = layouts[section_index];
        const dictionary::CatalogSection& section = *layout.section->section;
        const std::string key = SectionKey(group.id, section.id);
        const std::set<std::string> scope(section.item_ids.begin(),
                                          section.item_ids.end());
        AddButton("dict:expand-section:" + key,
                  layout.expanded ? Tr(L"Collapse category", L"折叠分类")
                                  : Tr(L"Expand category", L"展开分类"),
                  {panel_x + 10, row_y + 5, panel_x + 34, row_y + 29},
                  WidgetStyle::Link, layout.expanded ? L"⌄" : L"›")
            .surface = colors.preview_bg;
        AddTriRow("dict:section:" + key, ui::Widen(section.title), {},
                  {panel_x + 36, row_y + 2, panel_x + panel_width - 8,
                   row_y + 36},
                  TriState(scope, dict_enabled_), locked,
                  ui::Narrow(SelectedCountText(
                      english, EnabledCount(scope, dict_enabled_),
                      static_cast<int>(scope.size()))))
            .surface = colors.preview_bg;
        widgets_.back().label_weight = FW_SEMIBOLD;
        row_y += 38;
        if (!layout.expanded) {
          if (section_index + 1 < layouts.size()) {
            row_y += 6;
          }
          continue;
        }
        for (size_t item_index = 0; item_index < layout.section->items.size();
             ++item_index) {
          const auto* item = layout.section->items[item_index];
          const bool enabled = dict_enabled_.count(item->id) > 0;
          std::wstring subtitle = ui::Widen(item->description);
          if (subtitle.empty()) {
            subtitle = ui::Widen(item->import_name);
          }
          AddTriRow("dict:item:" + item->id, ui::Widen(item->title),
                    subtitle,
                    {panel_x + 46, row_y, panel_x + panel_width - 8,
                     row_y + 62},
                    enabled ? 1 : 0, locked,
                    ui::Narrow(FormatBytes(item->size_bytes)))
              .surface = colors.preview_bg;
          if (item_index + 1 < layout.section->items.size()) {
            Line(panel_x + 60, panel_x + panel_width - 14, row_y + 61,
                 colors.hairline);
          }
          row_y += 62;
        }
        if (section_index + 1 < layouts.size()) {
          row_y += 6;
        }
      }
    }
    y = gy + group_h + 12;
  }

  // Policy note matching the macOS page.
  const int policy_h = 58;
  Round({x, y, right, y + policy_h}, 12, colors.card, colors.hairline, 1);
  Label(L"✓", {x + 15, y + 17, x + 37, y + 41}, 13, colors.success,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  const std::wstring policy =
      dict_unmanaged_override_
          ? Tr(L"Automatic management is paused. The original file, personal dictionaries, sync snapshots and third-party schemas remain untouched.",
               L"自动管理已暂停。原始文件、个人词库、用户词库同步快照和第三方方案均不会被修改。")
          : Tr(L"Bundled extensions are checksum-verified. Switches rewrite only the managed rime_ice.dict.yaml and never touch personal dictionaries, sync snapshots or third-party schemas.",
               L"所有扩展来自随包固定资源并通过内容校验。开关只改写用户目录中的受管 rime_ice.dict.yaml，不改个人词库、用户词库同步快照和第三方方案。");
  Label(policy, {x + 46, y + 9, right - 16, y + policy_h - 8}, 11,
        colors.secondary,
        DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
  y += policy_h + 10;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
