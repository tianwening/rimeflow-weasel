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

std::string CountText(int selected, int total) {
  return std::to_string(selected) + " / " + std::to_string(total);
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
  const int logical_client_width =
      MulDiv(client_w_, 96, static_cast<int>(dpi_));

  AddEdit("dict.search", Tr(L"Search dictionaries", L"搜索词库或领域"),
          dict_search_,
          {logical_client_width - 292, 22, logical_client_width - 32, 52},
          {}, false, false, true);

  // Fixed base dictionary summary.
  Round({x, y, x + width, y + 70}, 12, colors.card, colors.hairline, 1);
  Label(Tr(L"Rime Ice base vocabulary", L"雾凇基础字词"),
        {x + 16, y + 10, x + 260, y + 32}, 13, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  Label(Tr(L"Common characters, words and supplemental terms",
           L"常用字、基础词和补充词"),
        {x + 16, y + 34, x + width - 190, y + 56}, 11, colors.secondary);
  Label(Tr(L"✓ Always on", L"✓ 始终启用"),
        {x + width - 130, y + 14, x + width - 16, y + 38}, 11,
        colors.accent, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  y += 70 + 16;

  if (!dict_available_) {
    const int error_h = 132;
    Round({x, y, x + width, y + error_h}, 12, colors.card,
          colors.destructive, 1);
    Label(ui::Widen(dict_error_.empty() ? "无法读取内置词库目录" : dict_error_),
          {x + 20, y + 22, x + width - 20, y + 60}, 13, colors.destructive,
          DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    AddButton("dict:retry", Tr(L"Retry", L"重试"),
              {x + width - 118, y + 80, x + width - 20, y + 112},
              WidgetStyle::Ghost, Tr(L"Retry", L"重试"));
    y += error_h + 12;
    return;
  }

  if (dict_unmanaged_override_) {
    Round({x, y, x + width, y + 46}, 10, colors.card, colors.hairline, 1);
    Label(Tr(L"Detected a hand-edited rime_ice.dict.yaml; automatic management is paused.",
             L"检测到手工维护的 rime_ice.dict.yaml，已暂停自动管理。原始文件不会被修改。"),
          {x + 14, y + 4, x + width - 14, y + 42}, 12, colors.destructive,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += 54;
  }

  int enabled_total = 0;
  int all_total = 0;
  for (const auto& item : dict_catalog_.optional_items) {
    ++all_total;
    if (dict_enabled_.count(item.id)) {
      ++enabled_total;
    }
  }
  Label(Tr(L"Extension dictionaries", L"扩展词库"),
        {x, y, x + 220, y + 26}, 13, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  const std::wstring summary =
      (English() ? L"Enabled " : L"已启用 ") +
      std::to_wstring(enabled_total) + L" / " + std::to_wstring(all_total) +
      (English() ? L" items" : L" 项");
  Label(summary, {x + width - 260, y, x + width, y + 26}, 11,
        colors.secondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  y += 36;

  const std::wstring query = LowercaseWide(dict_search_);
  const bool searching = !query.empty();
  const auto groups = BuildVisibleGroups(dict_catalog_, query);
  if (groups.empty()) {
    const int empty_h = 132;
    Round({x, y, x + width, y + empty_h}, 12, colors.card, colors.hairline, 1);
    Label(Tr(L"No matching dictionaries or categories",
             L"没有匹配的词库或领域"),
          {x + 16, y + 40, x + width - 16, y + 70}, 13, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    Label(Tr(L"Try another name, source, version or license.",
             L"请尝试其他名称、说明、来源、版本或许可证。"),
          {x + 20, y + 72, x + width - 20, y + 100}, 11, colors.secondary,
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
    int body_h = 0;
    for (const auto& section : visible.sections) {
      const std::string key = SectionKey(group.id, section.section->id);
      const bool expanded =
          searching || dict_expanded_sections_.count(key) > 0;
      layouts.push_back({&section, expanded});
      if (group_expanded) {
        body_h += 40;
        if (expanded) {
          body_h += static_cast<int>(section.items.size()) * 52 + 4;
        }
      }
    }
    const int group_h = 80 + (group_expanded ? body_h + 8 : 0);
    const int gy = y;
    Round({x, gy, x + width, gy + group_h}, 12, colors.card, colors.hairline,
          1);

    AddButton("dict:expand:" + group.id,
              group_expanded ? Tr(L"Collapse group", L"折叠分组")
                             : Tr(L"Expand group", L"展开分组"),
              {x + 8, gy + 12, x + 38, gy + 50}, WidgetStyle::Link,
              group_expanded ? L"⌄" : L"›");

    const std::set<std::string> group_ids = group.ItemIds();
    AddTriRow("dict:group:" + group.id, ui::Widen(group.title),
              ui::Widen(group.description),
              {x + 38, gy + 8, x + width - 12, gy + 52},
              TriState(group_ids, dict_enabled_), locked,
              CountText(EnabledCount(group_ids, dict_enabled_),
                        static_cast<int>(group_ids.size())));

    const std::wstring meta =
        ui::Widen(group.version + " · " + group.source + " · " +
                  group.license) +
        L" · " + std::to_wstring(group.sections.size()) +
        (English() ? L" categories · " : L" 个分类 · ") +
        FormatBytes(TotalSize(group_ids, dict_catalog_));
    Label(meta, {x + 40, gy + 54, x + width - 14, gy + 74}, 11,
          colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    int row_y = gy + 82;
    if (group_expanded) {
      for (const auto& layout : layouts) {
        const dictionary::CatalogSection& section = *layout.section->section;
        const std::string key = SectionKey(group.id, section.id);
        const std::set<std::string> scope(section.item_ids.begin(),
                                          section.item_ids.end());
        AddButton("dict:expand-section:" + key,
                  layout.expanded ? Tr(L"Collapse category", L"折叠分类")
                                  : Tr(L"Expand category", L"展开分类"),
                  {x + 20, row_y + 4, x + 48, row_y + 36},
                  WidgetStyle::Link, layout.expanded ? L"⌄" : L"›");
        AddTriRow("dict:section:" + key, ui::Widen(section.title), {},
                  {x + 48, row_y + 2, x + width - 14, row_y + 38},
                  TriState(scope, dict_enabled_), locked,
                  CountText(EnabledCount(scope, dict_enabled_),
                            static_cast<int>(scope.size())));
        row_y += 40;
        if (!layout.expanded) {
          continue;
        }
        for (const auto* item : layout.section->items) {
          const bool enabled = dict_enabled_.count(item->id) > 0;
          std::wstring subtitle = ui::Widen(item->description);
          if (subtitle.empty()) {
            subtitle = ui::Widen(item->import_name);
          }
          AddTriRow("dict:item:" + item->id, ui::Widen(item->title),
                    subtitle, {x + 62, row_y + 2, x + width - 14, row_y + 50},
                    enabled ? 1 : 0, locked, ui::Narrow(FormatBytes(item->size_bytes)));
          Line(x + 62, x + width - 18, row_y + 51, colors.hairline);
          row_y += 52;
        }
        row_y += 4;
      }
      row_y += 6;
    }
    y = gy + group_h + 12;
  }
  y += 4;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
