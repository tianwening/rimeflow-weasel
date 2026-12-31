#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <WeaselUtility.h>

#include "RimeFlowJson.h"

#pragma comment(lib, "bcrypt.lib")

namespace rimeflow {
namespace dictionary {

struct CatalogItem {
  std::string id;
  std::string title;
  std::string description;
  std::string path;
  std::string import_name;
  int order = 0;
  int64_t size_bytes = 0;
  std::string sha256;
};

struct CatalogSection {
  std::string id;
  std::string title;
  std::vector<std::string> item_ids;
};

struct CatalogGroup {
  std::string id;
  std::string title;
  std::string description;
  std::string source;
  std::string source_url;
  std::string version;
  std::string license;
  bool default_expanded = false;
  std::vector<CatalogSection> sections;

  std::set<std::string> ItemIds() const {
    std::set<std::string> ids;
    for (const auto& section : sections) {
      ids.insert(section.item_ids.begin(), section.item_ids.end());
    }
    return ids;
  }
};

struct Catalog {
  std::string schema_id;
  std::string dictionary_file;
  std::vector<CatalogItem> fixed_imports;
  std::vector<CatalogItem> optional_items;
  std::vector<CatalogGroup> groups;

  const CatalogItem* FindItem(const std::string& id) const {
    for (const auto& item : optional_items) {
      if (item.id == id) {
        return &item;
      }
    }
    return nullptr;
  }
};

inline std::filesystem::path Utf8Path(const std::string& value) {
  return std::filesystem::path(u8tow(value));
}

inline bool ReadFileBytes(const std::filesystem::path& path,
                          std::string& out) {
  out.clear();
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return false;
  }
  out.assign(std::istreambuf_iterator<char>(stream),
             std::istreambuf_iterator<char>());
  return true;
}

inline bool IsReparsePoint(const std::filesystem::path& path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

inline bool WriteFileAtomic(const std::filesystem::path& path,
                            const std::string& data,
                            std::string& error) {
  const std::filesystem::path temp =
      path.wstring() + L".rimeflow-tmp-" +
      std::to_wstring(GetCurrentProcessId()) + L"-" +
      std::to_wstring(GetCurrentThreadId());
  HANDLE file = CreateFileW(
      temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法创建临时文件";
    return false;
  }
  DWORD written = 0;
  const BOOL wrote =
      data.empty() ||
      WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written,
                nullptr);
  if (!wrote || written != data.size()) {
    error = "写入文件失败";
    CloseHandle(file);
    DeleteFileW(temp.c_str());
    return false;
  }
  CloseHandle(file);
  if (!MoveFileExW(temp.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    error = "替换文件失败";
    DeleteFileW(temp.c_str());
    return false;
  }
  return true;
}

inline std::string Sha256Hex(const std::string& bytes) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD object_length = 0;
  DWORD result_length = 0;
  DWORD hash_length = 0;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
                                  nullptr, 0) < 0 ||
      BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_length),
                        sizeof(object_length), &result_length, 0) < 0 ||
      BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                        reinterpret_cast<PUCHAR>(&hash_length),
                        sizeof(hash_length), &result_length, 0) < 0) {
    if (algorithm) {
      BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    return {};
  }
  std::vector<UCHAR> object(object_length);
  std::vector<UCHAR> digest(hash_length);
  if (BCryptCreateHash(algorithm, &hash, object.data(), object_length,
                       nullptr, 0, 0) < 0 ||
      BCryptHashData(hash,
                     reinterpret_cast<PUCHAR>(
                         const_cast<char*>(bytes.data())),
                     static_cast<ULONG>(bytes.size()), 0) < 0 ||
      BCryptFinishHash(hash, digest.data(), hash_length, 0) < 0) {
    if (hash) {
      BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return {};
  }
  BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algorithm, 0);
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(hash_length * 2);
  for (const UCHAR byte : digest) {
    out.push_back(kHex[(byte >> 4) & 0x0F]);
    out.push_back(kHex[byte & 0x0F]);
  }
  return out;
}

class ManagedDictionaryStore {
 public:
  static constexpr const char* kManagedHeader =
      "# Managed by RimeFlow dictionary manager.";
  static constexpr const char* kDigestPrefix =
      "# rimeflow-managed-sha256: ";

  ManagedDictionaryStore() {
    const std::filesystem::path user(WeaselUserDataPath());
    const std::filesystem::path shared(WeaselSharedDataPath());
    user_directory_ = user;
    shared_directory_ = shared;
    catalog_path_ = shared / "rimeflow" / "dictionaries.json";
    built_in_dictionary_ = shared / "rime_ice.dict.yaml";
    managed_dictionary_ = user / "rime_ice.dict.yaml";
    state_path_ = user / "rimeflow" / "dictionaries.json";
  }

  const std::filesystem::path& user_directory() const {
    return user_directory_;
  }

  bool LoadCatalog(Catalog& catalog, std::string& error) const {
    std::string text;
    if (!ReadFileBytes(catalog_path_, text)) {
      error = "缺少词库目录资源 rimeflow/dictionaries.json";
      return false;
    }
    json::Value root;
    if (!json::Value::parse(text, root) || !root.is_object()) {
      error = "词库目录不是有效的 JSON";
      return false;
    }
    catalog = Catalog();
    catalog.schema_id =
        root.get_string("schemaId", root.get_string("schema_id"));
    catalog.dictionary_file =
        root.get_string("dictionaryFile", root.get_string("dictionary_file"));
    if (root.get_int("schemaVersion", root.get_int("schema_version")) != 2 ||
        catalog.schema_id != "rime_ice" ||
        catalog.dictionary_file != "rime_ice.dict.yaml") {
      error = "词库目录版本或方案标识无效";
      return false;
    }
    const json::Value* fixed = root.get("fixedImports");
    if (!fixed) {
      fixed = root.get("fixed_imports");
    }
    if (fixed) {
      if (fixed->is_array()) {
        for (const auto& value : fixed->as_array()) {
          CatalogItem item;
          if (!ParseItem(value, item, true, error)) {
            return false;
          }
          catalog.fixed_imports.push_back(std::move(item));
        }
      }
    }
    const json::Value* optional = root.get("optionalItems");
    if (!optional) {
      optional = root.get("optional_items");
    }
    if (optional) {
      if (optional->is_array()) {
        for (const auto& value : optional->as_array()) {
          CatalogItem item;
          if (!ParseItem(value, item, false, error)) {
            return false;
          }
          if (value.get_bool(
                  "defaultEnabled",
                  value.get_bool("default_enabled", false))) {
            error = "扩展词库必须默认关闭";
            return false;
          }
          catalog.optional_items.push_back(std::move(item));
        }
      }
    }
    if (const json::Value* groups = root.get("groups")) {
      if (groups->is_array()) {
        for (const auto& group_value : groups->as_array()) {
          CatalogGroup group;
          group.id = group_value.get_string("id");
          group.title = group_value.get_string("title");
          group.description = group_value.get_string("description");
          group.source = group_value.get_string("source");
          group.source_url = group_value.get_string(
              "sourceURL", group_value.get_string("source_url"));
          group.version = group_value.get_string("version");
          group.license = group_value.get_string("license");
          group.default_expanded = group_value.get_bool(
              "defaultExpanded",
              group_value.get_bool("default_expanded", false));
          if (group.id.empty() || group.title.empty() ||
              group.source.empty() || group.version.empty() ||
              group.license.empty()) {
            error = "词库分组缺少必要元数据";
            return false;
          }
          if (const json::Value* sections = group_value.get("sections")) {
            if (sections->is_array()) {
              for (const auto& section_value : sections->as_array()) {
                CatalogSection section;
                section.id = section_value.get_string("id");
                section.title = section_value.get_string("title");
                if (const json::Value* ids =
                        section_value.get("item_ids")) {
                  if (ids->is_array()) {
                    for (const auto& id : ids->as_array()) {
                      section.item_ids.push_back(id.as_string());
                    }
                  }
                }
                if (section.item_ids.empty()) {
                  const json::Value* camel_ids = section_value.get("itemIDs");
                  if (camel_ids && camel_ids->is_array()) {
                    for (const auto& id : camel_ids->as_array()) {
                      section.item_ids.push_back(id.as_string());
                    }
                  }
                }
                if (section.id.empty() || section.title.empty() ||
                    section.item_ids.empty()) {
                  error = "词库分类无效";
                  return false;
                }
                group.sections.push_back(std::move(section));
              }
            }
          }
          if (group.sections.empty()) {
            error = "词库分组没有分类";
            return false;
          }
          catalog.groups.push_back(std::move(group));
        }
      }
    }
    if (catalog.groups.empty()) {
      error = "词库目录没有分组";
      return false;
    }
    return ValidateCatalog(catalog, error);
  }

  bool LoadEnabled(const Catalog& catalog, std::set<std::string>& enabled) const {
    enabled = DefaultSelection(catalog);
    std::string text;
    if (!ReadFileBytes(state_path_, text)) {
      return true;
    }
    json::Value root;
    if (!json::Value::parse(text, root) || !root.is_object() ||
        (root.get_int("schema_version") != 1 &&
         root.get_int("schema_version") != 2)) {
      return true;
    }
    std::set<std::string> known;
    for (const auto& item : catalog.optional_items) {
      known.insert(item.id);
    }
    if (const json::Value* values = root.get("enabled")) {
      if (values->is_array()) {
        enabled.clear();
        for (const auto& value : values->as_array()) {
          if (known.count(value.as_string())) {
            enabled.insert(value.as_string());
          }
        }
      }
    }
    return true;
  }

  bool HasUnmanagedOverride() const {
    if (!std::filesystem::exists(managed_dictionary_)) {
      return false;
    }
    if (IsReparsePoint(managed_dictionary_)) {
      return true;
    }
    std::string text;
    return !ReadFileBytes(managed_dictionary_, text) ||
           !IsGeneratedOverride(text);
  }

  bool Apply(const Catalog& catalog,
             const std::set<std::string>& enabled,
             std::string& error) const {
    if (HasUnmanagedOverride()) {
      error = "检测到手工维护的 rime_ice.dict.yaml，已暂停自动管理";
      return false;
    }
    std::set<std::string> known;
    for (const auto& item : catalog.optional_items) {
      known.insert(item.id);
    }
    for (const auto& id : enabled) {
      if (!known.count(id)) {
        error = "词库目录里没有可选项：" + id;
        return false;
      }
    }
    std::string generated;
    if (!BuildManagedDictionary(catalog, enabled, generated, error)) {
      return false;
    }
    const bool had_managed_file =
        std::filesystem::exists(managed_dictionary_) &&
        !IsReparsePoint(managed_dictionary_);
    std::string previous_dictionary;
    if (had_managed_file &&
        !ReadFileBytes(managed_dictionary_, previous_dictionary)) {
      error = "无法读取原受管词库以准备安全回滚";
      return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(state_path_.parent_path(), ec);
    if (ec) {
      error = "无法创建用户词库目录";
      return false;
    }
    std::error_code ignore;
    std::filesystem::create_directories(user_directory_, ignore);

    json::Value state;
    json::Value enabled_array;
    json::Value::Array values;
    for (const auto& id : enabled) {
      values.emplace_back(id);
    }
    enabled_array = json::Value(std::move(values));
    state = json::Value(json::Value::Object{
        {"schema_version", json::Value(2)},
        {"enabled", enabled_array},
    });
    if (!WriteFileAtomic(managed_dictionary_, generated, error)) {
      return false;
    }
    if (!WriteFileAtomic(state_path_, state.dump() + "\n", error)) {
      std::string rollback_error;
      bool rolled_back = false;
      if (had_managed_file) {
        rolled_back =
            WriteFileAtomic(managed_dictionary_, previous_dictionary,
                            rollback_error);
      } else {
        rolled_back = DeleteFileW(managed_dictionary_.c_str()) != 0 ||
                      GetLastError() == ERROR_FILE_NOT_FOUND;
        if (!rolled_back) {
          rollback_error = "无法移除新生成的受管词库";
        }
      }
      if (!rolled_back) {
        error += "；恢复原受管词库失败：" + rollback_error;
      }
      return false;
    }
    return true;
  }

  std::set<std::string> DefaultSelection(const Catalog& catalog) const {
    (void)catalog;
    return {};
  }

  static std::set<std::string> ToggleScope(
      const std::set<std::string>& current,
      const std::set<std::string>& scope,
      bool enabled) {
    std::set<std::string> updated = current;
    if (enabled) {
      updated.insert(scope.begin(), scope.end());
    } else {
      for (const auto& id : scope) {
        updated.erase(id);
      }
    }
    return updated;
  }

 private:
  static bool ParseItem(const json::Value& value,
                        CatalogItem& item,
                        bool fixed_item,
                        std::string& error) {
    if (!value.is_object()) {
      error = "词库条目不是对象";
      return false;
    }
    item.id = value.get_string("id");
    item.title = value.get_string("title");
    item.description = value.get_string("description");
    item.path = value.get_string("path");
    item.import_name = value.get_string("import");
    item.order = static_cast<int>(value.get_int("order"));
    item.size_bytes =
        value.get_int("sizeBytes", value.get_int("size_bytes"));
    item.sha256 = value.get_string("sha256");
    if (item.id.empty() || item.path.empty() || item.import_name.empty()) {
      error = "词库条目缺少必要字段";
      return false;
    }
    if (item.path.find("..") != std::string::npos ||
        (!item.path.empty() &&
         (item.path.front() == '/' || item.path.front() == '\\'))) {
      error = "词库条目包含不安全路径";
      return false;
    }
    if (!fixed_item && item.title.empty()) {
      error = "扩展词库缺少名称";
      return false;
    }
    return true;
  }

  static bool ValidateCatalog(const Catalog& catalog, std::string& error) {
    std::set<std::string> ids;
    std::set<std::string> imports;
    for (const auto& item : catalog.optional_items) {
      if (!ids.insert(item.id).second ||
          !imports.insert(item.import_name).second) {
        error = "词库目录包含重复条目";
        return false;
      }
    }
    for (const auto& item : catalog.fixed_imports) {
      if (!ids.insert(item.id).second ||
          !imports.insert(item.import_name).second) {
        error = "词库目录包含重复固定导入";
        return false;
      }
    }
    std::set<std::string> visible;
    for (const auto& group : catalog.groups) {
      for (const auto& section : group.sections) {
        for (const auto& id : section.item_ids) {
          if (!ids.count(id) || !visible.insert(id).second) {
            error = "词库分类引用了未知或重复条目";
            return false;
          }
        }
      }
    }
    for (const auto& item : catalog.optional_items) {
      if (!visible.count(item.id)) {
        error = "词库条目未归入页面";
        return false;
      }
    }
    return true;
  }

  bool BuildManagedDictionary(const Catalog& catalog,
                              const std::set<std::string>& enabled,
                              std::string& out,
                              std::string& error) const {
    std::string source;
    if (!ReadFileBytes(built_in_dictionary_, source)) {
      error = "缺少随包 rime_ice.dict.yaml";
      return false;
    }
    std::vector<CatalogItem> selected = catalog.fixed_imports;
    for (const auto& item : catalog.optional_items) {
      if (enabled.count(item.id)) {
        selected.push_back(item);
      }
    }
    std::sort(selected.begin(), selected.end(),
              [](const CatalogItem& left, const CatalogItem& right) {
                return left.order != right.order
                           ? left.order < right.order
                           : left.id < right.id;
              });
    for (const auto& item : selected) {
      if (!std::filesystem::exists(shared_directory_ / Utf8Path(item.path))) {
        error = "缺少词库资源：" + item.path;
        return false;
      }
    }

    std::vector<std::string> lines = SplitLines(source);
    size_t import_index = static_cast<size_t>(-1);
    size_t end_index = static_cast<size_t>(-1);
    for (size_t index = 0; index < lines.size(); ++index) {
      std::string trimmed = Trim(lines[index]);
      if (import_index == static_cast<size_t>(-1) &&
          trimmed == "import_tables:") {
        import_index = index;
      } else if (import_index != static_cast<size_t>(-1) &&
                 trimmed == "...") {
        end_index = index;
        break;
      }
    }
    if (import_index == static_cast<size_t>(-1) ||
        end_index == static_cast<size_t>(-1)) {
      error = "无法识别 rime_ice.dict.yaml 的导入表";
      return false;
    }
    std::vector<std::string> replacement;
    replacement.reserve(selected.size());
    for (const auto& item : selected) {
      replacement.push_back("  - " + item.import_name);
    }
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(import_index + 1),
                lines.begin() + static_cast<std::ptrdiff_t>(end_index));
    lines.insert(
        lines.begin() + static_cast<std::ptrdiff_t>(import_index + 1),
        replacement.begin(), replacement.end());
    std::string body = std::string(kManagedHeader) +
                       "\n# Change selections in RimeFlow settings. Manual "
                       "edits may be replaced.\n";
    for (const auto& line : lines) {
      body += line;
      body += '\n';
    }
    const std::string digest = Sha256Hex(body);
    if (digest.empty()) {
      error = "无法计算受管词库摘要";
      return false;
    }
    out = body + kDigestPrefix + digest + "\n";
    return true;
  }

  static bool IsGeneratedOverride(const std::string& text) {
    const std::string prefix = std::string(kManagedHeader) + "\n";
    if (text.compare(0, prefix.size(), prefix) != 0) {
      return false;
    }
    const size_t marker = text.rfind(kDigestPrefix);
    if (marker == std::string::npos || marker <= 1 ||
        text[marker - 1] != '\n') {
      return false;
    }
    const std::string body = text.substr(0, marker);
    const size_t digest_start = marker + std::char_traits<char>::length(kDigestPrefix);
    const size_t line_end = text.find('\n', digest_start);
    if (line_end == std::string::npos || line_end - digest_start != 64 ||
        line_end + 1 != text.size()) {
      return false;
    }
    const std::string digest = text.substr(digest_start, 64);
    return Sha256Hex(body) == digest;
  }

  static std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
      const size_t end = text.find('\n', start);
      std::string line = text.substr(
          start, end == std::string::npos ? std::string::npos : end - start);
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      lines.push_back(std::move(line));
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
    if (!lines.empty() && lines.back().empty()) {
      lines.pop_back();
    }
    return lines;
  }

  static std::string Trim(const std::string& value) {
    size_t start = 0;
    while (start < value.size() &&
           (value[start] == ' ' || value[start] == '\t' ||
            value[start] == '\r')) {
      ++start;
    }
    size_t end = value.size();
    while (end > start &&
           (value[end - 1] == ' ' || value[end - 1] == '\t' ||
            value[end - 1] == '\r')) {
      --end;
    }
    return value.substr(start, end - start);
  }

  std::filesystem::path user_directory_;
  std::filesystem::path shared_directory_;
  std::filesystem::path catalog_path_;
  std::filesystem::path built_in_dictionary_;
  std::filesystem::path managed_dictionary_;
  std::filesystem::path state_path_;
};

}  // namespace dictionary
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
