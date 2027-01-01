#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "RimeFlowSettingsTheme.h"

#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

#pragma comment(lib, "bcrypt.lib")

std::filesystem::path WeaselUserDataPath();
std::filesystem::path WeaselSharedDataPath();

namespace rimeflow {
namespace settings {

namespace {

constexpr const char* kManagedSchemePrefix = "rimeflow_user_";

std::string Trim(const std::string& value) {
  size_t begin = 0;
  while (begin < value.size() &&
         (value[begin] == ' ' || value[begin] == '\t' ||
          value[begin] == '\r')) {
    ++begin;
  }
  size_t end = value.size();
  while (end > begin &&
         (value[end - 1] == ' ' || value[end - 1] == '\t' ||
          value[end - 1] == '\r')) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::string TrimLeft(const std::string& value) {
  size_t begin = 0;
  while (begin < value.size() && value[begin] == ' ') {
    ++begin;
  }
  return value.substr(begin);
}

std::string LowerAscii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](char ch) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  });
  return value;
}

std::string Sha256Hex(const std::string& bytes) {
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
      BCryptHashData(
          hash,
          reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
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

bool IsReadOnlyOrDirectoryOrReparse(const std::filesystem::path& path,
                                    DWORD* attributes_out = nullptr) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes_out) {
    *attributes_out = attributes;
  }
  return attributes == INVALID_FILE_ATTRIBUTES ||
         (attributes & (FILE_ATTRIBUTE_DIRECTORY |
                        FILE_ATTRIBUTE_REPARSE_POINT)) != 0;
}

bool IsRegularDirectory(const std::filesystem::path& path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

bool IsAllowedThemeFileName(const std::string& name) {
  if (name.size() <= 5 || name.size() > 120) {
    return false;
  }
  if (LowerAscii(name.substr(name.size() - 5)) != ".yaml") {
    return false;
  }
  const std::string stem = name.substr(0, name.size() - 5);
  if (stem.empty()) {
    return false;
  }
  for (const unsigned char ch : stem) {
    if (!(std::isalnum(ch) || ch == '_' || ch == '-')) {
      return false;
    }
  }
  return true;
}

struct YamlLine {
  std::string raw;
  std::string content;
  int indent = 0;

  bool ignorable() const {
    return content.empty() || content.front() == '#';
  }
};

bool BuildSourceLines(const std::string& text,
                      std::vector<YamlLine>& lines,
                      std::string& error) {
  lines.clear();
  std::string normalized = text;
  if (normalized.size() >= 3 &&
      static_cast<unsigned char>(normalized[0]) == 0xEF &&
      static_cast<unsigned char>(normalized[1]) == 0xBB &&
      static_cast<unsigned char>(normalized[2]) == 0xBF) {
    normalized.erase(0, 3);
  }
  size_t start = 0;
  while (start <= normalized.size()) {
    size_t end = normalized.find('\n', start);
    std::string raw = normalized.substr(
        start, end == std::string::npos ? std::string::npos : end - start);
    if (!raw.empty() && raw.back() == '\r') {
      raw.pop_back();
    }
    YamlLine line;
    line.raw = raw;
    int indent = 0;
    while (indent < static_cast<int>(raw.size())) {
      if (raw[indent] == ' ') {
        ++indent;
      } else if (raw[indent] == '\t') {
        error = "缩进中不能使用制表符";
        return false;
      } else {
        break;
      }
    }
    line.indent = indent;
    line.content = Trim(raw.substr(static_cast<size_t>(indent)));
    lines.push_back(std::move(line));
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return true;
}

std::string NormalizedText(const std::vector<YamlLine>& lines) {
  std::string out;
  for (size_t i = 0; i < lines.size(); ++i) {
    out += lines[i].raw;
    if (i + 1 < lines.size() || !out.empty()) {
      out.push_back('\n');
    }
  }
  while (out.size() > 1 && out[out.size() - 1] == '\n' &&
         out[out.size() - 2] == '\n') {
    out.pop_back();
  }
  return out;
}

// Finds the first YAML key/value colon that is outside quotes and outside a
// trailing comment.
size_t FindKeyValueColon(const std::string& content) {
  bool single = false;
  bool double_quote = false;
  bool escaped = false;
  for (size_t i = 0; i < content.size(); ++i) {
    const char ch = content[i];
    if (double_quote) {
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        double_quote = false;
      }
      continue;
    }
    if (single) {
      if (ch == '\'') {
        if (i + 1 < content.size() && content[i + 1] == '\'') {
          ++i;
        } else {
          single = false;
        }
      }
      continue;
    }
    if (ch == '"') {
      double_quote = true;
    } else if (ch == '\'') {
      single = true;
    } else if (ch == '#') {
      return std::string::npos;
    } else if (ch == ':') {
      return i;
    }
  }
  return std::string::npos;
}

bool SplitKeyValue(const std::string& content,
                   std::string& key,
                   std::string& value) {
  const size_t colon = FindKeyValueColon(content);
  if (colon == std::string::npos) {
    return false;
  }
  key = Trim(content.substr(0, colon));
  value = Trim(content.substr(colon + 1));
  if (key.empty()) {
    return false;
  }
  return true;
}

std::string UnquoteScalar(const std::string& value, bool* ok = nullptr) {
  if (ok) {
    *ok = true;
  }
  if (value.empty()) {
    return {};
  }
  if (value.front() == '"') {
    std::string out;
    bool escaped = false;
    for (size_t i = 1; i < value.size(); ++i) {
      const char ch = value[i];
      if (escaped) {
        switch (ch) {
          case 'n':
            out.push_back('\n');
            break;
          case 'r':
            out.push_back('\r');
            break;
          case 't':
            out.push_back('\t');
            break;
          default:
            out.push_back(ch);
            break;
        }
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        return out;
      } else {
        out.push_back(ch);
      }
    }
    if (ok) {
      *ok = false;
    }
    return {};
  }
  if (value.front() == '\'') {
    std::string out;
    for (size_t i = 1; i < value.size(); ++i) {
      if (value[i] == '\'') {
        if (i + 1 < value.size() && value[i + 1] == '\'') {
          out.push_back('\'');
          ++i;
        } else {
          return out;
        }
      } else {
        out.push_back(value[i]);
      }
    }
    if (ok) {
      *ok = false;
    }
    return {};
  }
  size_t comment = std::string::npos;
  bool escaped = false;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '\\' && !escaped) {
      escaped = true;
      continue;
    }
    if (value[i] == '#' && !escaped &&
        (i == 0 || value[i - 1] == ' ' || value[i - 1] == '\t')) {
      comment = i;
      break;
    }
    escaped = false;
  }
  return Trim(value.substr(0, comment));
}

std::string QuoteYaml(const std::string& value) {
  bool needs_quote = value.empty();
  for (size_t i = 0; i < value.size(); ++i) {
    const unsigned char ch = static_cast<unsigned char>(value[i]);
    if (ch == ':' || ch == '#' || ch == '"' || ch == '\'' || ch == '\\' ||
        ch == '\n' || ch == '\r' || ch == '\t' || ch == '{' || ch == '}' ||
        ch == '[' || ch == ']' || ch == ',' || ch == '&' || ch == '*' ||
        ch == '!' || ch == '|' || ch == '>' || ch == '%' || ch == '@' ||
        ch == '`' || ch < 0x20) {
      needs_quote = true;
    }
    if (ch == ' ' && (i == 0 || i + 1 == value.size())) {
      needs_quote = true;
    }
  }
  if (value == "true" || value == "false" || value == "null" ||
      value == "~") {
    needs_quote = true;
  }
  if (!needs_quote) {
    return value;
  }
  std::string out = "\"";
  for (const char ch : value) {
    switch (ch) {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(ch);
        break;
    }
  }
  out.push_back('"');
  return out;
}

std::string ReplaceScalarOnLine(const std::string& raw_content,
                                const std::string& value) {
  // raw_content is the text after the indentation.
  const size_t colon = FindKeyValueColon(raw_content);
  if (colon == std::string::npos) {
    return raw_content;
  }
  return raw_content.substr(0, colon) + ": " + QuoteYaml(value);
}

std::string DecodeHexDigit(char ch, bool& ok) {
  if (ch >= '0' && ch <= '9') {
    return std::string(1, ch);
  }
  if (ch >= 'a' && ch <= 'f') {
    return std::string(1, ch);
  }
  if (ch >= 'A' && ch <= 'F') {
    return std::string(1, ch);
  }
  ok = false;
  return {};
}

bool ParseHexValue(const std::string& text, uint32_t& out) {
  std::string digits = text;
  if (digits.rfind("0x", 0) == 0 || digits.rfind("0X", 0) == 0) {
    digits.erase(0, 2);
  } else if (!digits.empty() && digits.front() == '#') {
    digits.erase(0, 1);
  }
  if (digits.empty()) {
    return false;
  }
  if (digits.size() == 3 || digits.size() == 4) {
    std::string expanded;
    for (const char ch : digits) {
      expanded.push_back(ch);
      expanded.push_back(ch);
    }
    digits = expanded;
  }
  if (digits.size() != 6 && digits.size() != 8) {
    return false;
  }
  uint64_t value = 0;
  for (const char ch : digits) {
    value <<= 4;
    if (ch >= '0' && ch <= '9') {
      value |= static_cast<uint32_t>(ch - '0');
    } else if (ch >= 'a' && ch <= 'f') {
      value |= static_cast<uint32_t>(ch - 'a' + 10);
    } else if (ch >= 'A' && ch <= 'F') {
      value |= static_cast<uint32_t>(ch - 'A' + 10);
    } else {
      return false;
    }
  }
  out = static_cast<uint32_t>(value);
  return true;
}

std::wstring NormalizeFormat(const std::string& format) {
  const std::string format_lower = LowerAscii(Trim(format));
  if (format_lower == "argb") {
    return L"argb";
  }
  if (format_lower == "rgba") {
    return L"rgba";
  }
  return L"abgr";
}

ThemeColor DecodeColor(uint32_t raw, const std::wstring& format,
                       bool six_digit) {
  ThemeColor color;
  if (six_digit) {
    if (format == L"argb") {
      raw |= 0xFF000000u;
    } else if (format == L"rgba") {
      raw = (raw << 8) | 0xFFu;
    } else {
      raw |= 0xFF000000u;
    }
  }
  if (format == L"argb") {
    color.a = static_cast<uint8_t>((raw >> 24) & 0xFF);
    color.r = static_cast<uint8_t>((raw >> 16) & 0xFF);
    color.g = static_cast<uint8_t>((raw >> 8) & 0xFF);
    color.b = static_cast<uint8_t>(raw & 0xFF);
  } else if (format == L"rgba") {
    color.r = static_cast<uint8_t>((raw >> 24) & 0xFF);
    color.g = static_cast<uint8_t>((raw >> 16) & 0xFF);
    color.b = static_cast<uint8_t>((raw >> 8) & 0xFF);
    color.a = static_cast<uint8_t>(raw & 0xFF);
  } else {
    color.a = static_cast<uint8_t>((raw >> 24) & 0xFF);
    color.b = static_cast<uint8_t>((raw >> 16) & 0xFF);
    color.g = static_cast<uint8_t>((raw >> 8) & 0xFF);
    color.r = static_cast<uint8_t>(raw & 0xFF);
  }
  return color;
}

ThemeColor ColorOr(const ThemeScheme& scheme,
                   const std::wstring& format,
                   const char* key,
                   const ThemeColor& fallback) {
  auto it = scheme.values.find(key);
  if (it == scheme.values.end()) {
    return fallback;
  }
  ThemeColor color;
  const std::string format_utf8 = format == L"argb"
                                      ? "argb"
                                      : (format == L"rgba" ? "rgba" : "abgr");
  if (!ParseThemeColor(it->second, format_utf8, color)) {
    return fallback;
  }
  return color;
}

bool VerifyDirectChild(const std::filesystem::path& directory,
                       const std::filesystem::path& path) {
  const std::filesystem::path parent = path.parent_path();
  if (parent.empty() || _wcsicmp(parent.c_str(), directory.c_str()) != 0) {
    return false;
  }
  return true;
}

void CloseHandleIfValid(HANDLE& handle) {
  if (handle && handle != INVALID_HANDLE_VALUE) {
    CloseHandle(handle);
  }
  handle = INVALID_HANDLE_VALUE;
}

bool ReadIdentityFromHandle(HANDLE handle,
                            ThemeFileIdentity& out,
                            std::string& content,
                            std::string& error) {
  FILE_BASIC_INFO basic = {};
  if (!GetFileInformationByHandleEx(handle, FileBasicInfo, &basic,
                                    sizeof(basic))) {
    error = "无法读取文件属性";
    return false;
  }
  if ((basic.FileAttributes &
       (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
    error = "不是可安全操作的普通文件";
    return false;
  }
  BY_HANDLE_FILE_INFORMATION info = {};
  if (!GetFileInformationByHandle(handle, &info)) {
    error = "无法核对文件身份";
    return false;
  }
  out.volume_serial =
      (static_cast<uint64_t>(info.nFileIndexHigh) << 32) |
      info.nFileIndexLow;
  out.size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) |
             info.nFileSizeLow;
  out.last_write_time =
      (static_cast<uint64_t>(basic.LastWriteTime.HighPart) << 32) |
      basic.LastWriteTime.LowPart;
  out.change_time =
      (static_cast<uint64_t>(basic.ChangeTime.HighPart) << 32) |
      basic.ChangeTime.LowPart;
  out.attributes = basic.FileAttributes;

  content.clear();
  LARGE_INTEGER zero = {};
  if (!SetFilePointerEx(handle, zero, nullptr, FILE_BEGIN)) {
    error = "无法定位文件";
    return false;
  }
  std::string bytes;
  bytes.resize(static_cast<size_t>(out.size));
  size_t offset = 0;
  while (offset < bytes.size()) {
    const DWORD request =
        static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, 1u << 20));
    DWORD read = 0;
    if (!ReadFile(handle, bytes.data() + offset, request, &read, nullptr) ||
        read == 0) {
      error = "读取文件失败";
      return false;
    }
    offset += read;
  }
  out.sha256 = Sha256Hex(bytes);
  if (out.sha256.empty()) {
    error = "无法计算文件摘要";
    return false;
  }
  content = std::move(bytes);
  return true;
}

bool OpenThemeFileForIdentity(const std::filesystem::path& path,
                              DWORD desired_access,
                              HANDLE& handle,
                              ThemeFileIdentity& identity,
                              std::string& content,
                              std::string& error,
                              DWORD share_mode = FILE_SHARE_READ |
                                                 FILE_SHARE_WRITE |
                                                 FILE_SHARE_DELETE) {
  handle = CreateFileW(
      path.c_str(), desired_access, share_mode, nullptr, OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
      error = "皮肤文件已不存在";
    } else if (code == ERROR_ACCESS_DENIED) {
      error = "没有权限读取该皮肤文件";
    } else {
      error = "无法打开皮肤文件";
    }
    handle = INVALID_HANDLE_VALUE;
    return false;
  }
  if (!ReadIdentityFromHandle(handle, identity, content, error)) {
    CloseHandleIfValid(handle);
    return false;
  }
  return true;
}

bool LoadBuiltInSchemesFromRime(std::vector<BuiltInScheme>& schemes,
                                std::string& error);

}  // namespace

std::wstring Utf8ToWide(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  const int length = MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()),
                                         nullptr, 0);
  if (length <= 0) {
    return {};
  }
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                      result.data(), length);
  return result;
}

std::string WideToUtf8(const std::wstring& value) {
  if (value.empty()) {
    return {};
  }
  const int length = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()),
                                         nullptr, 0, nullptr, nullptr);
  if (length <= 0) {
    return {};
  }
  std::string result(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                      result.data(), length, nullptr, nullptr);
  return result;
}

std::string PathToUtf8(const std::filesystem::path& path) {
  return WideToUtf8(path.wstring());
}

uint64_t NowUnixMillis() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count());
}

std::filesystem::path SettingsUserDataPath() {
  return WeaselUserDataPath();
}

std::filesystem::path SettingsSharedDataPath() {
  return WeaselSharedDataPath();
}

bool ParseThemeColor(const std::string& value,
                     const std::string& color_format,
                     ThemeColor& out) {
  const std::string trimmed = Trim(value);
  if (trimmed.empty()) {
    return false;
  }
  const std::wstring format = NormalizeFormat(color_format);
  const bool explicit_hex =
      trimmed.front() == '#' || trimmed.rfind("0x", 0) == 0 ||
      trimmed.rfind("0X", 0) == 0;
  if (explicit_hex || !std::isdigit(static_cast<unsigned char>(trimmed[0]))) {
    uint32_t raw = 0;
    if (!ParseHexValue(trimmed, raw)) {
      return false;
    }
    std::string digits = trimmed;
    if (!digits.empty() && digits.front() == '#') {
      digits.erase(0, 1);
    } else if (digits.rfind("0x", 0) == 0 || digits.rfind("0X", 0) == 0) {
      digits.erase(0, 2);
    }
    const bool six_digit = digits.size() == 3 || digits.size() == 6;
    out = DecodeColor(raw, format, six_digit);
    return true;
  }
  uint64_t numeric = 0;
  for (const char ch : trimmed) {
    if (ch < '0' || ch > '9') {
      return false;
    }
    numeric = numeric * 10 + static_cast<uint64_t>(ch - '0');
    if (numeric > 0xFFFFFFFFull) {
      return false;
    }
  }
  const bool six_digit = numeric <= 0xFFFFFFull;
  out = DecodeColor(static_cast<uint32_t>(numeric), format, six_digit);
  return true;
}

ThemeColor ThemeColorFromRgba(uint32_t rgba) {
  ThemeColor color;
  color.r = static_cast<uint8_t>((rgba >> 24) & 0xFF);
  color.g = static_cast<uint8_t>((rgba >> 16) & 0xFF);
  color.b = static_cast<uint8_t>((rgba >> 8) & 0xFF);
  color.a = static_cast<uint8_t>(rgba & 0xFF);
  return color;
}

std::string NormalizeThemeColor(const std::string& value,
                                const std::string& color_format,
                                bool* valid) {
  ThemeColor color;
  const bool ok = ParseThemeColor(value, color_format, color);
  if (valid) {
    *valid = ok;
  }
  if (!ok) {
    return Trim(value);
  }
  const std::wstring format = NormalizeFormat(color_format);
  uint32_t raw = 0;
  if (format == L"argb") {
    raw = (static_cast<uint32_t>(color.a) << 24) |
          (static_cast<uint32_t>(color.r) << 16) |
          (static_cast<uint32_t>(color.g) << 8) |
          static_cast<uint32_t>(color.b);
  } else if (format == L"rgba") {
    raw = (static_cast<uint32_t>(color.r) << 24) |
          (static_cast<uint32_t>(color.g) << 16) |
          (static_cast<uint32_t>(color.b) << 8) |
          static_cast<uint32_t>(color.a);
  } else {
    raw = (static_cast<uint32_t>(color.a) << 24) |
          (static_cast<uint32_t>(color.b) << 16) |
          (static_cast<uint32_t>(color.g) << 8) |
          static_cast<uint32_t>(color.r);
  }
  char buffer[16] = {};
  sprintf_s(buffer, sizeof(buffer), "0x%08X", raw);
  return buffer;
}

ThemePalette ResolveThemePalette(const ThemeScheme& scheme) {
  auto format_it = scheme.values.find("color_format");
  const std::wstring format =
      NormalizeFormat(format_it == scheme.values.end() ? "" : format_it->second);
  const ThemeColor white{255, 255, 255, 255};
  const ThemeColor black{0, 0, 0, 255};
  const ThemeColor transparent{0, 0, 0, 0};

  ThemePalette palette;
  palette.back = ColorOr(scheme, format, "back_color", white);
  palette.shadow = ColorOr(scheme, format, "shadow_color", transparent);
  palette.text = ColorOr(scheme, format, "text_color", black);
  palette.candidate_text =
      ColorOr(scheme, format, "candidate_text_color", palette.text);
  palette.candidate_back =
      ColorOr(scheme, format, "candidate_back_color", palette.back);
  palette.border = ColorOr(scheme, format, "border_color", palette.text);
  palette.candidate_border =
      ColorOr(scheme, format, "candidate_border_color", palette.border);
  palette.candidate_shadow =
      ColorOr(scheme, format, "candidate_shadow_color", transparent);
  palette.label = ColorOr(scheme, format, "label_color", palette.text);
  palette.comment =
      ColorOr(scheme, format, "comment_text_color", palette.candidate_text);
  palette.hilited_text =
      ColorOr(scheme, format, "hilited_text_color", palette.text);
  palette.hilited_back =
      ColorOr(scheme, format, "hilited_back_color", palette.back);
  palette.hilited_candidate_text = ColorOr(
      scheme, format, "hilited_candidate_text_color", palette.hilited_text);
  palette.hilited_candidate_back = ColorOr(
      scheme, format, "hilited_candidate_back_color", palette.hilited_back);
  palette.hilited_label = ColorOr(
      scheme, format, "hilited_label_color", palette.hilited_candidate_text);
  palette.hilited_comment = ColorOr(
      scheme, format, "hilited_comment_text_color", palette.hilited_text);
  palette.hilited_mark = ColorOr(
      scheme, format, "hilited_mark_color", palette.hilited_candidate_text);
  return palette;
}

bool ParseThemeYaml(const std::string& text,
                    const std::string& fallback_title,
                    ThemeParseResult& out,
                    std::string& error) {
  std::vector<YamlLine> lines;
  if (!BuildSourceLines(text, lines, error)) {
    return false;
  }
  bool have_name = false;
  bool have_light = false;
  bool have_dark = false;
  int section = 0;  // 1 light, 2 dark
  int child_indent = -1;
  out = ThemeParseResult();
  for (const auto& line : lines) {
    if (line.ignorable()) {
      continue;
    }
    if (line.indent == 0) {
      section = 0;
      child_indent = -1;
      std::string key;
      std::string value;
      if (!SplitKeyValue(line.content, key, value)) {
        continue;
      }
      bool key_ok = true;
      key = UnquoteScalar(key, &key_ok);
      if (!key_ok) {
        error = "顶层键格式无效";
        return false;
      }
      if (key == "name") {
        if (have_name) {
          error = "name 重复";
          return false;
        }
        bool value_ok = true;
        out.title = UnquoteScalar(value, &value_ok);
        if (!value_ok) {
          error = "name 不是有效标量";
          return false;
        }
        have_name = true;
      } else if (key == "light" || key == "dark") {
        if (!Trim(value).empty()) {
          error = key + " 必须是映射";
          return false;
        }
        if (key == "light") {
          if (have_light) {
            error = "light 重复";
            return false;
          }
          have_light = true;
          section = 1;
        } else {
          if (have_dark) {
            error = "dark 重复";
            return false;
          }
          have_dark = true;
          section = 2;
        }
      }
      continue;
    }
    if (section == 0) {
      continue;
    }
    if (child_indent < 0) {
      child_indent = line.indent;
    }
    if (line.indent != child_indent) {
      continue;
    }
    std::string key;
    std::string value;
    if (!SplitKeyValue(line.content, key, value)) {
      continue;
    }
    bool key_ok = true;
    bool value_ok = true;
    key = UnquoteScalar(key, &key_ok);
    std::string parsed_value = UnquoteScalar(value, &value_ok);
    if (!key_ok || !value_ok || key.empty()) {
      error = "映射项格式无效";
      return false;
    }
    ThemeScheme& scheme = section == 1 ? out.light : out.dark;
    if (!scheme.values.emplace(key, parsed_value).second) {
      error = (section == 1 ? "light." : "dark.") + key + " 重复";
      return false;
    }
  }
  if (!have_light || !have_dark) {
    error = "必须同时包含 light 和 dark";
    return false;
  }
  if (out.title.empty()) {
    auto name_it = out.light.values.find("name");
    out.title = name_it != out.light.values.end() && !name_it->second.empty()
                    ? name_it->second
                    : fallback_title;
  }
  // Validate editable color values while allowing unknown extension fields.
  static const char* kColorKeys[] = {
      "back_color",        "shadow_color",
      "prevpage_color",    "nextpage_color",
      "text_color",        "candidate_text_color",
      "candidate_back_color", "border_color",
      "hilited_text_color", "hilited_back_color",
      "hilited_candidate_text_color", "hilited_candidate_back_color",
      "candidate_shadow_color", "candidate_border_color",
      "hilited_candidate_shadow_color", "hilited_candidate_border_color",
      "hilited_shadow_color", "label_color",
      "hilited_label_color", "comment_text_color",
      "hilited_comment_text_color", "hilited_mark_color"};
  for (ThemeScheme* scheme : {&out.light, &out.dark}) {
    const std::string format =
        scheme->values.count("color_format")
            ? scheme->values.at("color_format")
            : "abgr";
    for (const char* key : kColorKeys) {
      auto it = scheme->values.find(key);
      if (it == scheme->values.end()) {
        continue;
      }
      ThemeColor unused;
      if (!ParseThemeColor(it->second, format, unused)) {
        error = std::string(key) + " 不是有效的颜色值";
        return false;
      }
    }
  }
  return true;
}

std::string RenderThemeYaml(const std::string& title,
                            const ThemeScheme& light,
                            const ThemeScheme& dark) {
  static const char* kOrdered[] = {
      "name",
      "author",
      "color_format",
      "back_color",
      "shadow_color",
      "prevpage_color",
      "nextpage_color",
      "text_color",
      "candidate_text_color",
      "candidate_back_color",
      "border_color",
      "candidate_border_color",
      "candidate_shadow_color",
      "label_color",
      "comment_text_color",
      "hilited_text_color",
      "hilited_back_color",
      "hilited_candidate_text_color",
      "hilited_candidate_back_color",
      "hilited_candidate_border_color",
      "hilited_candidate_shadow_color",
      "hilited_shadow_color",
      "hilited_label_color",
      "hilited_comment_text_color",
      "hilited_mark_color",
  };
  std::string out =
      "# RimeFlow user theme. Built-in themes are never modified.\n";
  out += "name: " + QuoteYaml(title) + "\n";
  const auto append_section = [&](const char* name,
                                  const ThemeScheme& scheme) {
    out += name;
    out += ":\n";
    std::set<std::string> written;
    for (const char* key : kOrdered) {
      auto it = scheme.values.find(key);
      if (it == scheme.values.end()) {
        continue;
      }
      const std::string value =
          std::string(key) == "name" && name[0] == 'd' && it->second.empty()
              ? title
              : it->second;
      out += "  ";
      out += key;
      out += ": ";
      out += QuoteYaml(value);
      out += "\n";
      written.insert(key);
    }
    for (const auto& item : scheme.values) {
      if (written.count(item.first)) {
        continue;
      }
      out += "  ";
      out += item.first;
      out += ": ";
      out += QuoteYaml(item.second);
      out += "\n";
    }
  };
  ThemeScheme light_copy = light;
  ThemeScheme dark_copy = dark;
  if (!light_copy.values.count("name") || light_copy.values["name"].empty()) {
    light_copy.values["name"] = title;
  }
  if (!dark_copy.values.count("name") || dark_copy.values["name"].empty()) {
    dark_copy.values["name"] = title;
  }
  append_section("light", light_copy);
  append_section("dark", dark_copy);
  return out;
}

bool UpdateThemeYaml(const std::string& text,
                     const std::string& title,
                     const std::map<std::string, std::string>& light_updates,
                     const std::map<std::string, std::string>& dark_updates,
                     std::string& out,
                     std::string& error) {
  std::vector<YamlLine> lines;
  if (!BuildSourceLines(text, lines, error)) {
    return false;
  }

  auto find_top_level = [&](const std::string& wanted) -> int {
    for (size_t i = 0; i < lines.size(); ++i) {
      if (lines[i].ignorable() || lines[i].indent != 0) {
        continue;
      }
      std::string key;
      std::string value;
      if (!SplitKeyValue(lines[i].content, key, value)) {
        continue;
      }
      bool ok = true;
      if (LowerAscii(UnquoteScalar(key, &ok)) == wanted && ok) {
        return static_cast<int>(i);
      }
    }
    return -1;
  };

  const auto update_top_scalar = [&](const std::string& key,
                                     const std::string& value) -> bool {
    int index = find_top_level(key);
    if (index < 0) {
      lines.insert(lines.begin(), YamlLine{key + ": " + QuoteYaml(value),
                                           key + ": " + QuoteYaml(value), 0});
      return true;
    }
    const std::string indent(
        static_cast<size_t>(lines[index].indent), ' ');
    lines[index].raw = indent + ReplaceScalarOnLine(lines[index].content, value);
    lines[index].content = Trim(lines[index].raw);
    return true;
  };

  const auto update_section = [&](const std::string& section,
                                  const std::map<std::string, std::string>& updates)
      -> bool {
    const int section_index = find_top_level(section);
    if (section_index < 0) {
      error = section + " 段缺失";
      return false;
    }
    int section_end = static_cast<int>(lines.size());
    for (size_t i = static_cast<size_t>(section_index + 1); i < lines.size();
         ++i) {
      if (!lines[i].ignorable() && lines[i].indent == 0) {
        section_end = static_cast<int>(i);
        break;
      }
    }
    int child_indent = -1;
    for (int i = section_index + 1; i < section_end; ++i) {
      if (!lines[static_cast<size_t>(i)].ignorable()) {
        child_indent = lines[static_cast<size_t>(i)].indent;
        break;
      }
    }
    if (child_indent <= 0) {
      child_indent = 2;
    }
    for (const auto& update : updates) {
      int found = -1;
      int found_count = 0;
      for (int i = section_index + 1; i < section_end; ++i) {
        if (lines[static_cast<size_t>(i)].ignorable() ||
            lines[static_cast<size_t>(i)].indent != child_indent) {
          continue;
        }
        std::string key;
        std::string value;
        if (!SplitKeyValue(lines[static_cast<size_t>(i)].content, key,
                           value)) {
          continue;
        }
        bool ok = true;
        if (LowerAscii(UnquoteScalar(key, &ok)) == LowerAscii(update.first) &&
            ok) {
          found = i;
          ++found_count;
        }
      }
      if (found_count > 1) {
        error = section + "." + update.first + " 重复";
        return false;
      }
      if (found >= 0) {
        const std::string indent(
            static_cast<size_t>(lines[static_cast<size_t>(found)].indent), ' ');
        lines[static_cast<size_t>(found)].raw =
            indent + ReplaceScalarOnLine(
                         lines[static_cast<size_t>(found)].content,
                         update.second);
        lines[static_cast<size_t>(found)].content =
            Trim(lines[static_cast<size_t>(found)].raw);
      } else {
        int insert_at = section_end;
        while (insert_at > section_index + 1 &&
               lines[static_cast<size_t>(insert_at - 1)].ignorable()) {
          --insert_at;
        }
        std::string raw(static_cast<size_t>(child_indent), ' ');
        raw += update.first + ": " + QuoteYaml(update.second);
        lines.insert(lines.begin() + insert_at,
                     YamlLine{raw, Trim(raw), child_indent});
        ++section_end;
      }
    }
    return true;
  };

  if (!title.empty()) {
    update_top_scalar("name", title);
  }
  if (!update_section("light", light_updates) ||
      !update_section("dark", dark_updates)) {
    return false;
  }
  out = NormalizedText(lines);
  return true;
}

bool ParseBuiltInWeaselYaml(const std::string& text,
                            std::vector<BuiltInScheme>& schemes,
                            std::string& error) {
  std::vector<YamlLine> lines;
  if (!BuildSourceLines(text, lines, error)) {
    return false;
  }
  schemes.clear();
  std::string default_scheme;
  bool in_style = false;
  for (const auto& line : lines) {
    if (line.ignorable()) {
      continue;
    }
    if (line.indent == 0) {
      std::string key;
      std::string value;
      if (SplitKeyValue(line.content, key, value)) {
        bool ok = true;
        key = UnquoteScalar(key, &ok);
        in_style = key == "style" && Trim(value).empty();
      }
    } else if (in_style && line.indent <= 2) {
      std::string key;
      std::string value;
      if (SplitKeyValue(line.content, key, value)) {
        bool ok = true;
        if (LowerAscii(UnquoteScalar(key, &ok)) == "color_scheme") {
          default_scheme = UnquoteScalar(value);
        }
      }
    }
  }
  int section_index = -1;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (lines[i].ignorable() || lines[i].indent != 0) {
      continue;
    }
    std::string key;
    std::string value;
    if (SplitKeyValue(lines[i].content, key, value) &&
        UnquoteScalar(key) == "preset_color_schemes" && Trim(value).empty()) {
      section_index = static_cast<int>(i);
      break;
    }
  }
  if (section_index < 0) {
    error = "weasel.yaml 缺少 preset_color_schemes";
    return false;
  }
  int scheme_indent = -1;
  int field_indent = -1;
  BuiltInScheme* current = nullptr;
  for (size_t i = static_cast<size_t>(section_index + 1); i < lines.size();
       ++i) {
    const YamlLine& line = lines[i];
    if (line.ignorable()) {
      continue;
    }
    if (line.indent == 0) {
      break;
    }
    if (scheme_indent < 0) {
      scheme_indent = line.indent;
    }
    if (line.indent == scheme_indent) {
      std::string key;
      std::string value;
      if (!SplitKeyValue(line.content, key, value) || !Trim(value).empty()) {
        current = nullptr;
        continue;
      }
      bool ok = true;
      key = UnquoteScalar(key, &ok);
      if (!ok || key.empty() || key.rfind(kManagedSchemePrefix, 0) == 0) {
        current = nullptr;
        continue;
      }
      schemes.push_back(BuiltInScheme{});
      current = &schemes.back();
      current->id = key;
      field_indent = -1;
      continue;
    }
    if (!current) {
      continue;
    }
    if (field_indent < 0) {
      field_indent = line.indent;
    }
    if (line.indent != field_indent) {
      continue;
    }
    std::string key;
    std::string value;
    if (!SplitKeyValue(line.content, key, value)) {
      continue;
    }
    bool key_ok = true;
    bool value_ok = true;
    key = UnquoteScalar(key, &key_ok);
    value = UnquoteScalar(value, &value_ok);
    if (!key_ok || !value_ok || key.empty()) {
      continue;
    }
    current->scheme.values[key] = value;
  }
  for (auto& scheme : schemes) {
    auto name_it = scheme.scheme.values.find("name");
    scheme.title = name_it != scheme.scheme.values.end() &&
                           !name_it->second.empty()
                       ? name_it->second
                       : scheme.id;
    scheme.is_default = !default_scheme.empty()
                            ? LowerAscii(scheme.id) == LowerAscii(default_scheme)
                            : false;
  }
  if (!schemes.empty()) {
    bool have_default = false;
    for (const auto& scheme : schemes) {
      have_default = have_default || scheme.is_default;
    }
    if (!have_default) {
      schemes.front().is_default = true;
    }
  } else {
    error = "weasel.yaml 中没有可用的配色方案";
    return false;
  }
  return true;
}

ThemeStore::ThemeStore(BuiltInSchemeLoader loader)
    : builtin_loader_(std::move(loader)) {
  user_directory_ = SettingsUserDataPath();
  themes_directory_ = user_directory_ / L"rimeflow" / L"skins";
  config_path_ = user_directory_ / L"weasel.custom.yaml";
}

std::string ThemeStore::SchemeToken(const std::string& file_name) {
  const std::string digest = Sha256Hex(LowerAscii(file_name));
  return digest.substr(0, 16);
}

std::string ThemeStore::UniqueThemeStem(const std::string& title) const {
  (void)title;
  const uint64_t stamp = NowUnixMillis();
  for (int suffix = 0; suffix < 1000; ++suffix) {
    std::string stem = "rimeflow-theme-" + std::to_string(stamp);
    if (suffix > 0) {
      stem += "-" + std::to_string(suffix);
    }
    const std::filesystem::path candidate =
        themes_directory_ / (std::wstring(stem.begin(), stem.end()) + L".yaml");
    if (!std::filesystem::exists(candidate)) {
      return stem;
    }
  }
  return "rimeflow-theme-" + std::to_string(stamp) + "-overflow";
}

bool ThemeStore::PrepareThemesDirectory(std::filesystem::path& out,
                                        std::string& error) const {
  out = themes_directory_;
  std::error_code ec;
  if (!std::filesystem::exists(user_directory_, ec)) {
    std::filesystem::create_directories(user_directory_, ec);
    if (ec) {
      error = "无法创建用户数据目录";
      return false;
    }
  }
  if (!IsRegularDirectory(user_directory_)) {
    error = "用户数据目录不可用";
    return false;
  }
  for (const auto& dir : {user_directory_ / L"rimeflow", themes_directory_}) {
    if (std::filesystem::exists(dir, ec)) {
      if (ec || !IsRegularDirectory(dir)) {
        error = "皮肤目录不是安全的普通目录";
        return false;
      }
    } else {
      std::filesystem::create_directory(dir, ec);
      if (ec || !IsRegularDirectory(dir)) {
        error = "无法创建皮肤目录";
        return false;
      }
    }
  }
  return true;
}

bool ThemeStore::ValidateThemePath(const std::string& file_name,
                                   std::filesystem::path& out,
                                   std::string& error) const {
  if (!IsAllowedThemeFileName(file_name)) {
    error = "文件名只能包含字母、数字、下划线和连字符";
    return false;
  }
  std::filesystem::path directory;
  if (!PrepareThemesDirectory(directory, error)) {
    return false;
  }
  const std::filesystem::path candidate =
      directory / std::filesystem::path(Utf8ToWide(file_name));
  if (!VerifyDirectChild(directory, candidate)) {
    error = "皮肤文件必须直接位于受管皮肤目录";
    return false;
  }
  out = candidate;
  return true;
}

bool ThemeStore::ReadThemeFile(const std::filesystem::path& path,
                               std::string& text,
                               std::string& error) const {
  HANDLE handle = INVALID_HANDLE_VALUE;
  ThemeFileIdentity identity;
  if (!OpenThemeFileForIdentity(path, GENERIC_READ, handle, identity, text,
                                error)) {
    return false;
  }
  CloseHandleIfValid(handle);
  return true;
}

bool ThemeStore::WriteThemeFileAtomic(const std::filesystem::path& path,
                                      const std::string& text,
                                      std::string& error) const {
  std::filesystem::path directory;
  if (!PrepareThemesDirectory(directory, error)) {
    return false;
  }
  if (path.parent_path() != directory) {
    error = "皮肤文件不在受管目录";
    return false;
  }
  if (std::filesystem::exists(path)) {
    DWORD attrs = 0;
    if (IsReadOnlyOrDirectoryOrReparse(path, &attrs)) {
      error = "皮肤文件不是可安全替换的普通文件";
      return false;
    }
    if ((attrs & FILE_ATTRIBUTE_READONLY) != 0) {
      error = "皮肤文件为只读";
      return false;
    }
  }
  const std::filesystem::path temp =
      directory / (L"." + path.filename().wstring() + L".rimeflow-tmp-" +
                   std::to_wstring(GetCurrentProcessId()) + L"-" +
                   std::to_wstring(GetCurrentThreadId()));
  HANDLE file = CreateFileW(
      temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法创建皮肤临时文件";
    return false;
  }
  bool ok = true;
  size_t written_total = 0;
  while (written_total < text.size()) {
    DWORD written = 0;
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(text.size() - written_total, 1u << 20));
    if (!WriteFile(file, text.data() + written_total, chunk, &written,
                   nullptr) ||
        written == 0) {
      ok = false;
      break;
    }
    written_total += written;
  }
  FlushFileBuffers(file);
  CloseHandle(file);
  if (!ok) {
    DeleteFileW(temp.c_str());
    error = "写入皮肤文件失败";
    return false;
  }
  if (!MoveFileExW(temp.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD code = GetLastError();
    DeleteFileW(temp.c_str());
    error = code == ERROR_ACCESS_DENIED ? "没有权限替换皮肤文件"
                                         : "替换皮肤文件失败";
    return false;
  }
  return true;
}

ThemeCatalog ThemeStore::LoadCatalog() const {
  ThemeCatalog catalog;
  std::vector<BuiltInScheme> builtins;
  std::string builtin_error;
  if (builtin_loader_) {
    builtins = builtin_loader_(builtin_error);
  } else {
    LoadBuiltInSchemesFromRime(builtins, builtin_error);
  }
  if (!builtin_error.empty()) {
    catalog.issues.emplace_back("weasel.yaml", builtin_error);
  }
  for (const auto& builtin : builtins) {
    if (builtin.id.empty() ||
        builtin.id.rfind(kManagedSchemePrefix, 0) == 0) {
      continue;
    }
    ThemeRecord record;
    record.identifier = "builtin:" + builtin.id;
    record.title = builtin.title.empty() ? builtin.id : builtin.title;
    record.detail = "内置配色";
    record.origin = ThemeOrigin::BuiltIn;
    record.is_default = builtin.is_default;
    record.light_scheme_id = builtin.id;
    record.dark_scheme_id = builtin.id;
    record.light = builtin.scheme;
    record.dark = builtin.scheme;
    catalog.themes.push_back(std::move(record));
  }

  std::error_code ec;
  if (!std::filesystem::exists(themes_directory_, ec)) {
    return catalog;
  }
  const DWORD dir_attrs = GetFileAttributesW(themes_directory_.c_str());
  if (dir_attrs == INVALID_FILE_ATTRIBUTES ||
      (dir_attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
      (dir_attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    catalog.issues.emplace_back("skins", "皮肤目录不是安全的普通目录，已忽略");
    return catalog;
  }

  const std::wstring pattern = themes_directory_.wstring() + L"\\*.yaml";
  WIN32_FIND_DATAW find_data = {};
  HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
  if (find == INVALID_HANDLE_VALUE) {
    if (GetLastError() != ERROR_FILE_NOT_FOUND) {
      catalog.issues.emplace_back("skins", "无法读取用户皮肤目录");
    }
    return catalog;
  }
  std::vector<std::wstring> names;
  do {
    if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      continue;
    }
    names.emplace_back(find_data.cFileName);
  } while (FindNextFileW(find, &find_data));
  FindClose(find);
  std::sort(names.begin(), names.end(), [](const std::wstring& left,
                                           const std::wstring& right) {
    return _wcsicmp(left.c_str(), right.c_str()) < 0;
  });

  for (const auto& wide_name : names) {
    const std::string file_name = WideToUtf8(wide_name);
    const std::filesystem::path path = themes_directory_ / wide_name;
    if (!IsAllowedThemeFileName(file_name)) {
      catalog.issues.emplace_back(file_name,
                                  "文件名只能包含字母、数字、下划线和连字符");
      continue;
    }
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
            0) {
      catalog.issues.emplace_back(file_name, "不是普通文件，已忽略");
      continue;
    }
    std::string text;
    std::string error;
    if (!ReadThemeFile(path, text, error)) {
      catalog.issues.emplace_back(file_name, error);
      continue;
    }
    const std::string stem = file_name.substr(0, file_name.size() - 5);
    ThemeParseResult parsed;
    if (!ParseThemeYaml(text, stem, parsed, error)) {
      catalog.issues.emplace_back(file_name, error);
      continue;
    }
    ThemeRecord record;
    record.identifier = "user:" + file_name;
    record.title = parsed.title.empty() ? stem : parsed.title;
    record.detail = "我的皮肤 · " + file_name;
    record.origin = ThemeOrigin::User;
    record.file_name = file_name;
    record.light_scheme_id =
        std::string(kManagedSchemePrefix) + SchemeToken(file_name) + "_light";
    record.dark_scheme_id =
        std::string(kManagedSchemePrefix) + SchemeToken(file_name) + "_dark";
    record.light = std::move(parsed.light);
    record.dark = std::move(parsed.dark);
    catalog.themes.push_back(std::move(record));
  }
  return catalog;
}

bool ThemeStore::CreateTheme(const ThemeRecord* source,
                             const std::string& title,
                             const ThemeScheme* blank_light,
                             const ThemeScheme* blank_dark,
                             ThemeRecord& out,
                             std::string& error) const {
  const std::wstring wide_title = Utf8ToWide(Trim(title));
  if (wide_title.empty() || wide_title.size() > 80) {
    error = "皮肤名称不能为空且不能超过 80 个字符";
    return false;
  }
  std::filesystem::path directory;
  if (!PrepareThemesDirectory(directory, error)) {
    return false;
  }
  const std::string stem = UniqueThemeStem(title);
  const std::filesystem::path target =
      directory / std::filesystem::path(Utf8ToWide(stem + ".yaml"));
  std::string content;
  if (source) {
    if (source->is_user()) {
      std::filesystem::path source_path;
      if (!ValidateThemePath(source->file_name, source_path, error) ||
          !ReadThemeFile(source_path, content, error)) {
        return false;
      }
      std::string updated;
      if (!UpdateThemeYaml(content, Trim(title), {}, {}, updated, error)) {
        return false;
      }
      content = std::move(updated);
    } else {
      ThemeScheme light = source->light;
      ThemeScheme dark = source->dark;
      light.values["name"] = Trim(title);
      dark.values["name"] = Trim(title);
      content = RenderThemeYaml(Trim(title), light, dark);
    }
  } else {
    ThemeScheme light = blank_light ? *blank_light : ThemeScheme();
    ThemeScheme dark = blank_dark ? *blank_dark : ThemeScheme();
    if (!light.values.count("name") || light.values["name"].empty()) {
      light.values["name"] = Trim(title);
    }
    if (!dark.values.count("name") || dark.values["name"].empty()) {
      dark.values["name"] = Trim(title);
    }
    content = RenderThemeYaml(Trim(title), light, dark);
  }
  ThemeParseResult deadline_check;
  if (!ParseThemeYaml(content, stem, deadline_check, error)) {
    return false;
  }
  if (!WriteThemeFileAtomic(target, content, error)) {
    return false;
  }
  const ThemeCatalog catalog = LoadCatalog();
  const std::string id = "user:" + stem + ".yaml";
  if (const ThemeRecord* record = catalog.Find(id)) {
    out = *record;
    return true;
  }
  error = "新皮肤写入后无法重新读取";
  return false;
}

bool ThemeStore::SaveUserTheme(
    const ThemeRecord& theme,
    const std::string& title,
    const std::map<std::string, std::string>& light_updates,
    const std::map<std::string, std::string>& dark_updates,
    ThemeRecord& out,
    std::string& error) const {
  if (!theme.is_user()) {
    error = "内置或外部配色为只读，不能直接修改";
    return false;
  }
  const std::wstring wide_title = Utf8ToWide(Trim(title));
  if (wide_title.empty() || wide_title.size() > 80) {
    error = "皮肤名称不能为空且不能超过 80 个字符";
    return false;
  }
  std::filesystem::path path;
  if (!ValidateThemePath(theme.file_name, path, error)) {
    return false;
  }
  std::string content;
  if (!ReadThemeFile(path, content, error)) {
    return false;
  }
  std::string updated;
  if (!UpdateThemeYaml(content, Trim(title), light_updates, dark_updates,
                       updated, error)) {
    return false;
  }
  ThemeParseResult parsed;
  if (!ParseThemeYaml(updated, theme.file_name.substr(0, theme.file_name.size() - 5),
                      parsed, error)) {
    return false;
  }
  if (!WriteThemeFileAtomic(path, updated, error)) {
    return false;
  }
  const ThemeRecord* saved = LoadCatalog().Find(theme.identifier);
  if (!saved) {
    error = "保存后无法重新读取皮肤";
    return false;
  }
  out = *saved;
  return true;
}

bool ThemeStore::CreateThemeFromEdits(
    const ThemeRecord* source,
    const std::string& title,
    const std::map<std::string, std::string>& light_updates,
    const std::map<std::string, std::string>& dark_updates,
    ThemeRecord& out,
    std::string& error) const {
  const std::string clean_title = Trim(title);
  const std::wstring wide_title = Utf8ToWide(clean_title);
  if (wide_title.empty() || wide_title.size() > 80) {
    error = "皮肤名称不能为空且不能超过 80 个字符";
    return false;
  }
  std::filesystem::path directory;
  if (!PrepareThemesDirectory(directory, error)) {
    return false;
  }
  const std::string stem = UniqueThemeStem(clean_title);
  const std::filesystem::path target =
      directory / std::filesystem::path(Utf8ToWide(stem + ".yaml"));
  std::string content;
  if (source && source->is_user()) {
    std::filesystem::path source_path;
    if (!ValidateThemePath(source->file_name, source_path, error) ||
        !ReadThemeFile(source_path, content, error)) {
      return false;
    }
    std::map<std::string, std::string> light = light_updates;
    std::map<std::string, std::string> dark = dark_updates;
    light["name"] = clean_title;
    dark["name"] = clean_title;
    std::string updated;
    if (!UpdateThemeYaml(content, clean_title, light, dark, updated, error)) {
      return false;
    }
    content = std::move(updated);
  } else {
    ThemeScheme light = source ? source->light : ThemeScheme();
    ThemeScheme dark = source ? source->dark : ThemeScheme();
    for (const auto& update : light_updates) {
      light.values[update.first] = update.second;
    }
    for (const auto& update : dark_updates) {
      dark.values[update.first] = update.second;
    }
    light.values["name"] = clean_title;
    dark.values["name"] = clean_title;
    content = RenderThemeYaml(clean_title, light, dark);
  }
  ThemeParseResult parsed;
  if (!ParseThemeYaml(content, stem, parsed, error)) {
    return false;
  }
  if (!WriteThemeFileAtomic(target, content, error)) {
    return false;
  }
  const ThemeCatalog catalog = LoadCatalog();
  const std::string id = "user:" + stem + ".yaml";
  if (const ThemeRecord* record = catalog.Find(id)) {
    out = *record;
    return true;
  }
  error = "新皮肤写入后无法重新读取";
  return false;
}

bool ThemeStore::CaptureUserThemeIdentity(const ThemeRecord& theme,
                                          ThemeFileIdentity& out,
                                          std::string& error) const {
  if (!theme.is_user()) {
    error = "内置或外部配色为只读";
    return false;
  }
  std::filesystem::path path;
  if (!ValidateThemePath(theme.file_name, path, error)) {
    return false;
  }
  HANDLE handle = INVALID_HANDLE_VALUE;
  std::string content;
  if (!OpenThemeFileForIdentity(path, GENERIC_READ, handle, out, content,
                                error)) {
    return false;
  }
  CloseHandleIfValid(handle);
  return true;
}

bool ThemeStore::DeleteUserTheme(const ThemeRecord& theme,
                                 const ThemeFileIdentity& expected,
                                 std::string& error) const {
  if (!theme.is_user()) {
    error = "内置或外部配色为只读";
    return false;
  }
  std::filesystem::path path;
  if (!ValidateThemePath(theme.file_name, path, error)) {
    return false;
  }
  HANDLE handle = INVALID_HANDLE_VALUE;
  ThemeFileIdentity current;
  std::string content;
  if (!OpenThemeFileForIdentity(path, DELETE | GENERIC_READ, handle, current,
                                content, error, FILE_SHARE_READ)) {
    return false;
  }
  if (!(current == expected)) {
    CloseHandleIfValid(handle);
    error = "皮肤文件内容、身份或属性已变化，请刷新后重试";
    return false;
  }
  if ((current.attributes & FILE_ATTRIBUTE_READONLY) != 0) {
    CloseHandleIfValid(handle);
    error = "皮肤文件为只读";
    return false;
  }
  FILE_DISPOSITION_INFO disposition = {};
  disposition.DeleteFile = TRUE;
  const BOOL ok =
      SetFileInformationByHandle(handle, FileDispositionInfo, &disposition,
                                 sizeof(disposition));
  const DWORD code = ok ? ERROR_SUCCESS : GetLastError();
  CloseHandleIfValid(handle);
  if (!ok) {
    error = code == ERROR_ACCESS_DENIED ? "没有权限删除皮肤文件"
                                        : "删除皮肤文件失败";
    return false;
  }
  return true;
}

bool ThemeStore::ValidateManagedConfigurationWritable(std::string& error) const {
  if (std::filesystem::exists(config_path_)) {
    const DWORD attrs = GetFileAttributesW(config_path_.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
            0) {
      error = "外观配置文件不是安全的普通文件";
      return false;
    }
    if ((attrs & FILE_ATTRIBUTE_READONLY) != 0) {
      error = "外观配置文件为只读";
      return false;
    }
    HANDLE handle = CreateFileW(
        config_path_.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      error = "外观配置文件不可写";
      return false;
    }
    CloseHandle(handle);
  } else {
    const std::filesystem::path parent = config_path_.parent_path();
    if (!IsRegularDirectory(parent)) {
      error = "用户配置目录不可写";
      return false;
    }
    const std::filesystem::path probe =
        parent / (L".weasel.custom.rimeflow-probe-" +
                  std::to_wstring(GetCurrentProcessId()) + L"-" +
                  std::to_wstring(GetCurrentThreadId()));
    HANDLE handle = CreateFileW(
        probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      error = "外观配置文件无法创建";
      return false;
    }
    CloseHandle(handle);
  }
  return true;
}

ThemeBatchDeleteResult ThemeStore::ExecuteBatchDelete(
    const std::vector<ThemeDeleteTarget>& targets,
    const std::string& applied_light_scheme_id,
    const std::string& applied_dark_scheme_id,
    const std::string& preview_theme_id,
    const ThemeReconcileHandler& reconcile,
    const std::function<bool()>& reload) const {
  ThemeBatchDeleteResult result;
  if (targets.empty()) {
    result.configuration_error = "请选择要删除的自定义皮肤";
    return result;
  }
  std::set<std::string> ids;
  for (const auto& target : targets) {
    if (!ids.insert(target.theme.identifier).second) {
      result.configuration_error = "选择中包含重复项";
      return result;
    }
  }

  const ThemeCatalog latest = LoadCatalog();
  std::vector<ThemeDeleteTarget> verified;
  std::vector<HANDLE> handles;
  std::vector<std::filesystem::path> paths;
  verified.reserve(targets.size());
  const auto close_handles = [&]() {
    for (HANDLE& handle : handles) {
      CloseHandleIfValid(handle);
    }
    handles.clear();
  };
  for (const auto& target : targets) {
    const ThemeRecord* current = latest.Find(target.theme.identifier);
    if (!current) {
      result.configuration_error =
          "皮肤列表已变化，请刷新后重新选择：" + target.theme.title;
      close_handles();
      return result;
    }
    if (!current->is_user()) {
      result.configuration_error =
          "内置或外部配色受保护，不能删除：" + current->title;
      close_handles();
      return result;
    }
    int same_file_count = 0;
    for (const auto& theme : latest.themes) {
      if (theme.is_user() && theme.file_name == current->file_name) {
        ++same_file_count;
      }
    }
    if (same_file_count != 1) {
      result.configuration_error =
          "皮肤文件归属不唯一，不能删除：" + current->title;
      close_handles();
      return result;
    }
    std::filesystem::path path;
    std::string error;
    if (!ValidateThemePath(current->file_name, path, error)) {
      result.configuration_error = current->title + "：" + error;
      close_handles();
      return result;
    }
    HANDLE handle = INVALID_HANDLE_VALUE;
    ThemeFileIdentity identity;
    std::string content;
    if (!OpenThemeFileForIdentity(path, DELETE | GENERIC_READ, handle,
                                  identity, content, error, FILE_SHARE_READ)) {
      result.configuration_error =
          "皮肤列表或文件已变化，请刷新后重试：" + current->title + "（" +
          error + "）";
      close_handles();
      return result;
    }
    if (!(identity == target.identity)) {
      CloseHandleIfValid(handle);
      result.configuration_error =
          "皮肤文件内容、身份或权限已变化，请刷新后重试：" + current->title;
      close_handles();
      return result;
    }
    if ((identity.attributes & FILE_ATTRIBUTE_READONLY) != 0) {
      CloseHandleIfValid(handle);
      result.configuration_error =
          "皮肤文件为只读，无法删除：" + current->title;
      close_handles();
      return result;
    }
    handles.push_back(handle);
    paths.push_back(path);
    verified.push_back({*current, identity});
  }

  std::string config_error;
  if (!ValidateManagedConfigurationWritable(config_error)) {
    close_handles();
    result.configuration_error = "无法安全更新外观配置：" + config_error;
    return result;
  }

  std::vector<ThemeRecord> remaining_user_themes;
  for (const auto& theme : latest.themes) {
    if (!theme.is_user()) {
      continue;
    }
    if (!ids.count(theme.identifier)) {
      remaining_user_themes.push_back(theme);
    }
  }
  std::set<std::string> removed_scheme_ids;
  bool deletes_applied = false;
  bool deletes_dark_reference = false;
  for (const auto& target : verified) {
    removed_scheme_ids.insert(target.theme.light_scheme_id);
    removed_scheme_ids.insert(target.theme.dark_scheme_id);
    if (!applied_light_scheme_id.empty() &&
        target.theme.light_scheme_id == applied_light_scheme_id) {
      deletes_applied = true;
    }
    if (!applied_dark_scheme_id.empty() &&
        target.theme.dark_scheme_id == applied_dark_scheme_id) {
      deletes_dark_reference = true;
    }
  }

  const ThemeRecord* fallback = nullptr;
  if (deletes_applied) {
    fallback = latest.DefaultBuiltIn();
    if (!fallback) {
      close_handles();
      result.configuration_error =
          "内置默认配色不可用，无法安全回退，未删除任何皮肤";
      return result;
    }
  }

  std::string dark_override;
  bool has_dark_override = false;
  if (deletes_applied) {
    if (fallback) {
      dark_override = fallback->dark_scheme_id;
      has_dark_override = true;
    }
  } else if (deletes_dark_reference) {
    for (const auto& theme : latest.themes) {
      if (theme.light_scheme_id == applied_light_scheme_id) {
        dark_override = theme.dark_scheme_id;
        has_dark_override = true;
        break;
      }
    }
    if (!has_dark_override) {
      const ThemeRecord* default_theme = latest.DefaultBuiltIn();
      if (default_theme) {
        dark_override = default_theme->dark_scheme_id;
        has_dark_override = true;
      }
    }
    result.dark_reference_followed_current = has_dark_override;
  }

  const std::vector<std::string> removed_ids(removed_scheme_ids.begin(),
                                             removed_scheme_ids.end());
  if (!reconcile || !reconcile(remaining_user_themes, fallback, dark_override,
                               has_dark_override, removed_ids, config_error)) {
    close_handles();
    result.configuration_error =
        "外观配置写入失败，未删除任何皮肤" +
        (config_error.empty() ? std::string() : "：" + config_error);
    return result;
  }
  result.configuration_updated = true;
  if (fallback) {
    result.has_fallback = true;
    result.fallback = *fallback;
  }

  for (size_t i = 0; i < verified.size(); ++i) {
    FILE_DISPOSITION_INFO disposition = {};
    disposition.DeleteFile = TRUE;
    const BOOL ok = handles[i] != INVALID_HANDLE_VALUE &&
                    SetFileInformationByHandle(
                        handles[i], FileDispositionInfo, &disposition,
                        sizeof(disposition));
    const DWORD code = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandleIfValid(handles[i]);
    if (ok) {
      result.deleted.push_back(verified[i].theme);
    } else {
      ThemeDeleteFailure failure;
      failure.identifier = verified[i].theme.identifier;
      failure.title = verified[i].theme.title;
      failure.reason =
          code == ERROR_ACCESS_DENIED ? "没有权限删除皮肤文件"
                                      : "删除皮肤文件失败";
      result.failures.push_back(std::move(failure));
      result.requires_refresh = true;
    }
  }
  if (!result.failures.empty() && reconcile) {
    std::set<std::string> deleted_ids;
    for (const auto& deleted : result.deleted) {
      deleted_ids.insert(deleted.identifier);
    }
    std::vector<ThemeRecord> remaining_after;
    for (const auto& theme : latest.themes) {
      if (!theme.is_user() || !deleted_ids.count(theme.identifier)) {
        remaining_after.push_back(theme);
      }
    }
    const ThemeRecord* recovery_fallback = nullptr;
    std::string recovery_dark;
    bool has_recovery_dark = false;
    bool applied_was_deleted = deletes_applied && !deleted_ids.empty();
    if (deletes_applied) {
      applied_was_deleted = false;
      for (const auto& deleted : result.deleted) {
        if (!applied_light_scheme_id.empty() &&
            deleted.light_scheme_id == applied_light_scheme_id) {
          applied_was_deleted = true;
        }
      }
    }
    if (applied_was_deleted) {
      recovery_fallback = latest.DefaultBuiltIn();
      if (recovery_fallback) {
        recovery_dark = recovery_fallback->dark_scheme_id;
        has_recovery_dark = true;
      }
    } else if (deletes_dark_reference) {
      bool dark_was_deleted = false;
      for (const auto& deleted : result.deleted) {
        if (!applied_dark_scheme_id.empty() &&
            deleted.dark_scheme_id == applied_dark_scheme_id) {
          dark_was_deleted = true;
        }
      }
      if (dark_was_deleted) {
        for (const auto& theme : latest.themes) {
          if (theme.light_scheme_id == applied_light_scheme_id) {
            recovery_dark = theme.dark_scheme_id;
            has_recovery_dark = true;
            break;
          }
        }
      } else {
        recovery_dark = applied_dark_scheme_id;
        has_recovery_dark = !recovery_dark.empty();
      }
    }
    std::string recovery_error;
    if (!reconcile(remaining_after, recovery_fallback, recovery_dark,
                   has_recovery_dark, removed_ids, recovery_error)) {
      result.configuration_error =
          "部分皮肤删除失败，且恢复外观配置失败，请重新打开设置并检查用户配置" +
          (recovery_error.empty() ? std::string() : "：" + recovery_error);
    }
  }
  if (result.deleted.empty()) {
    result.requires_refresh = true;
  }
  if (result.configuration_updated && reload) {
    if (!reload()) {
      result.reload_failed = true;
      result.requires_refresh = true;
    }
  }
  // Keep the preview state coherent even though the coordinator itself does
  // not own the appearance draft.
  if (!preview_theme_id.empty() && ids.count(preview_theme_id)) {
    result.requires_refresh = true;
  }
  return result;
}

namespace {

bool LoadBuiltInSchemesFromRime(std::vector<BuiltInScheme>& schemes,
                                std::string& error) {
  // Implemented in RimeFlowAppearanceSession.cpp through a loader passed to
  // ThemeStore. This fallback reads the bundled base YAML directly.
  const std::filesystem::path path =
      SettingsSharedDataPath() / L"weasel.yaml";
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法读取随包 weasel.yaml";
    return false;
  }
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
      size.QuadPart > 8 * 1024 * 1024) {
    CloseHandle(file);
    error = "weasel.yaml 大小异常";
    return false;
  }
  std::string text(static_cast<size_t>(size.QuadPart), '\0');
  size_t offset = 0;
  while (offset < text.size()) {
    DWORD read = 0;
    const DWORD request = static_cast<DWORD>(
        std::min<size_t>(text.size() - offset, 1u << 20));
    if (!ReadFile(file, text.data() + offset, request, &read, nullptr) ||
        read == 0) {
      CloseHandle(file);
      error = "读取 weasel.yaml 失败";
      return false;
    }
    offset += read;
  }
  CloseHandle(file);
  return ParseBuiltInWeaselYaml(text, schemes, error);
}

}  // namespace

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
