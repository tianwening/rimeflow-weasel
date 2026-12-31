#pragma once

#include <cstdint>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace rimeflow {
namespace json {

class Value {
 public:
  enum class Type { Null, Boolean, Int, Double, String, Array, Object };

  using Array = std::vector<Value>;
  using Object = std::map<std::string, Value>;

  Value() : type_(Type::Null) {}
  Value(std::nullptr_t) : type_(Type::Null) {}
  Value(bool value) : type_(Type::Boolean), bool_val_(value) {}
  Value(int value) : type_(Type::Int), int_val_(value) {}
  Value(int64_t value) : type_(Type::Int), int_val_(value) {}
  Value(uint64_t value)
      : type_(Type::Int), int_val_(static_cast<int64_t>(value)) {}
  Value(double value) : type_(Type::Double), double_val_(value) {}
  Value(const char* value)
      : type_(Type::String), str_val_(value ? value : "") {}
  Value(std::string value) : type_(Type::String), str_val_(std::move(value)) {}
  Value(Array value) : type_(Type::Array), arr_val_(std::move(value)) {}
  Value(Object value) : type_(Type::Object), obj_val_(std::move(value)) {}

  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::Null; }
  bool is_bool() const { return type_ == Type::Boolean; }
  bool is_number() const {
    return type_ == Type::Int || type_ == Type::Double;
  }
  bool is_string() const { return type_ == Type::String; }
  bool is_array() const { return type_ == Type::Array; }
  bool is_object() const { return type_ == Type::Object; }

  bool as_bool(bool fallback = false) const {
    return type_ == Type::Boolean ? bool_val_ : fallback;
  }

  int64_t as_int(int64_t fallback = 0) const {
    if (type_ == Type::Int)
      return int_val_;
    if (type_ == Type::Double)
      return static_cast<int64_t>(double_val_);
    return fallback;
  }

  uint64_t as_uint(uint64_t fallback = 0) const {
    if (type_ == Type::Int && int_val_ >= 0)
      return static_cast<uint64_t>(int_val_);
    if (type_ == Type::Double && double_val_ >= 0.0)
      return static_cast<uint64_t>(double_val_);
    return fallback;
  }

  const std::string& as_string() const {
    static const std::string kEmpty;
    return type_ == Type::String ? str_val_ : kEmpty;
  }

  std::string as_string(const std::string& fallback) const {
    return type_ == Type::String ? str_val_ : fallback;
  }

  const Array& as_array() const {
    static const Array kEmpty;
    return type_ == Type::Array ? arr_val_ : kEmpty;
  }

  const Object& as_object() const {
    static const Object kEmpty;
    return type_ == Type::Object ? obj_val_ : kEmpty;
  }

  const Value* get(const std::string& key) const {
    if (type_ != Type::Object)
      return nullptr;
    auto it = obj_val_.find(key);
    if (it == obj_val_.end())
      return nullptr;
    return &it->second;
  }

  bool has(const std::string& key) const { return get(key) != nullptr; }

  std::string get_string(const std::string& key,
                         const std::string& fallback = "") const {
    const Value* found = get(key);
    return (found && found->is_string()) ? found->as_string() : fallback;
  }

  bool get_bool(const std::string& key, bool fallback = false) const {
    const Value* found = get(key);
    return (found && found->is_bool()) ? found->as_bool() : fallback;
  }

  int64_t get_int(const std::string& key, int64_t fallback = 0) const {
    const Value* found = get(key);
    return (found && found->is_number()) ? found->as_int() : fallback;
  }

  uint64_t get_uint(const std::string& key, uint64_t fallback = 0) const {
    const Value* found = get(key);
    return (found && found->is_number()) ? found->as_uint() : fallback;
  }

  std::string dump() const {
    std::string out;
    dump_into(out);
    return out;
  }

  static bool parse(const std::string& input, Value& out) {
    Parser parser(input);
    parser.skip_ws();
    if (!parser.parse_value(out, 0))
      return false;
    parser.skip_ws();
    return parser.pos_ == input.size();
  }

 private:
  static void append_escaped(std::string& out, const std::string& text) {
    out.push_back('"');
    for (unsigned char ch : text) {
      switch (ch) {
        case '"':
          out.append("\\\"");
          break;
        case '\\':
          out.append("\\\\");
          break;
        case '\b':
          out.append("\\b");
          break;
        case '\f':
          out.append("\\f");
          break;
        case '\n':
          out.append("\\n");
          break;
        case '\r':
          out.append("\\r");
          break;
        case '\t':
          out.append("\\t");
          break;
        default:
          if (ch < 0x20) {
            static const char kHex[] = "0123456789abcdef";
            out.append("\\u00");
            out.push_back(kHex[(ch >> 4) & 0x0F]);
            out.push_back(kHex[ch & 0x0F]);
          } else {
            out.push_back(static_cast<char>(ch));
          }
          break;
      }
    }
    out.push_back('"');
  }

  void dump_into(std::string& out) const {
    switch (type_) {
      case Type::Null:
        out.append("null");
        break;
      case Type::Boolean:
        out.append(bool_val_ ? "true" : "false");
        break;
      case Type::Int:
        out.append(std::to_string(int_val_));
        break;
      case Type::Double: {
        std::ostringstream oss;
        oss << double_val_;
        out.append(oss.str());
        break;
      }
      case Type::String:
        append_escaped(out, str_val_);
        break;
      case Type::Array:
        out.push_back('[');
        for (size_t idx = 0; idx < arr_val_.size(); ++idx) {
          if (idx > 0)
            out.push_back(',');
          arr_val_[idx].dump_into(out);
        }
        out.push_back(']');
        break;
      case Type::Object: {
        out.push_back('{');
        bool first = true;
        for (const auto& entry : obj_val_) {
          if (!first)
            out.push_back(',');
          first = false;
          append_escaped(out, entry.first);
          out.push_back(':');
          entry.second.dump_into(out);
        }
        out.push_back('}');
        break;
      }
    }
  }

  struct Parser {
    const std::string& src_;
    size_t pos_ = 0;

    explicit Parser(const std::string& src) : src_(src) {}

    void skip_ws() {
      while (pos_ < src_.size()) {
        char ch = src_[pos_];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
          ++pos_;
        } else {
          break;
        }
      }
    }

    bool consume(const char* literal) {
      size_t idx = 0;
      while (literal[idx] != '\0') {
        if (pos_ + idx >= src_.size() || src_[pos_ + idx] != literal[idx]) {
          return false;
        }
        ++idx;
      }
      pos_ += idx;
      return true;
    }

    static void append_utf8(std::string& out, uint32_t codepoint) {
      if (codepoint <= 0x7F) {
        out.push_back(static_cast<char>(codepoint));
      } else if (codepoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((codepoint >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
      } else if (codepoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((codepoint >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
      } else if (codepoint <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((codepoint >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
      }
    }

    bool parse_hex4(uint32_t& out) {
      if (pos_ + 4 > src_.size())
        return false;
      uint32_t value = 0;
      for (int idx = 0; idx < 4; ++idx) {
        char ch = src_[pos_++];
        value <<= 4;
        if (ch >= '0' && ch <= '9') {
          value |= static_cast<uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
          value |= static_cast<uint32_t>(10 + (ch - 'a'));
        } else if (ch >= 'A' && ch <= 'F') {
          value |= static_cast<uint32_t>(10 + (ch - 'A'));
        } else {
          return false;
        }
      }
      out = value;
      return true;
    }

    bool parse_string(std::string& out) {
      if (pos_ >= src_.size() || src_[pos_] != '"')
        return false;
      ++pos_;
      out.clear();
      while (pos_ < src_.size()) {
        char ch = src_[pos_++];
        if (ch == '"')
          return true;
        if (static_cast<unsigned char>(ch) < 0x20)
          return false;
        if (ch != '\\') {
          out.push_back(ch);
          continue;
        }
        if (pos_ >= src_.size())
          return false;
        char esc = src_[pos_++];
        switch (esc) {
          case '"':
            out.push_back('"');
            break;
          case '\\':
            out.push_back('\\');
            break;
          case '/':
            out.push_back('/');
            break;
          case 'b':
            out.push_back('\b');
            break;
          case 'f':
            out.push_back('\f');
            break;
          case 'n':
            out.push_back('\n');
            break;
          case 'r':
            out.push_back('\r');
            break;
          case 't':
            out.push_back('\t');
            break;
          case 'u': {
            uint32_t code = 0;
            if (!parse_hex4(code))
              return false;
            if (code >= 0xD800 && code <= 0xDBFF) {
              if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' &&
                  src_[pos_ + 1] == 'u') {
                pos_ += 2;
                uint32_t low = 0;
                if (!parse_hex4(low))
                  return false;
                if (low >= 0xDC00 && low <= 0xDFFF) {
                  code = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
                }
              }
            }
            append_utf8(out, code);
            break;
          }
          default:
            return false;
        }
      }
      return false;
    }

    bool parse_number(Value& out) {
      size_t start = pos_;
      if (pos_ < src_.size() && src_[pos_] == '-')
        ++pos_;
      if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9')
        return false;
      if (src_[pos_] == '0') {
        ++pos_;
      } else {
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9')
          ++pos_;
      }
      bool is_float = false;
      if (pos_ < src_.size() && src_[pos_] == '.') {
        is_float = true;
        ++pos_;
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9')
          return false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9')
          ++pos_;
      }
      if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
        is_float = true;
        ++pos_;
        if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-'))
          ++pos_;
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9')
          return false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9')
          ++pos_;
      }
      std::string token = src_.substr(start, pos_ - start);
      char* endptr = nullptr;
      if (!is_float) {
        long long parsed = std::strtoll(token.c_str(), &endptr, 10);
        if (endptr == token.c_str() + token.size()) {
          out = Value(static_cast<int64_t>(parsed));
          return true;
        }
      }
      double parsed_double = std::strtod(token.c_str(), &endptr);
      if (endptr != token.c_str() + token.size())
        return false;
      out = Value(parsed_double);
      return true;
    }

    bool parse_value(Value& out, int depth) {
      if (depth > 64)
        return false;
      skip_ws();
      if (pos_ >= src_.size())
        return false;
      char ch = src_[pos_];
      if (ch == 'n') {
        if (!consume("null"))
          return false;
        out = Value(nullptr);
        return true;
      }
      if (ch == 't') {
        if (!consume("true"))
          return false;
        out = Value(true);
        return true;
      }
      if (ch == 'f') {
        if (!consume("false"))
          return false;
        out = Value(false);
        return true;
      }
      if (ch == '"') {
        std::string str;
        if (!parse_string(str))
          return false;
        out = Value(std::move(str));
        return true;
      }
      if (ch == '[') {
        ++pos_;
        Array arr;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
          ++pos_;
          out = Value(std::move(arr));
          return true;
        }
        while (true) {
          Value elem;
          if (!parse_value(elem, depth + 1))
            return false;
          arr.push_back(std::move(elem));
          skip_ws();
          if (pos_ >= src_.size())
            return false;
          if (src_[pos_] == ']') {
            ++pos_;
            out = Value(std::move(arr));
            return true;
          }
          if (src_[pos_] != ',')
            return false;
          ++pos_;
        }
      }
      if (ch == '{') {
        ++pos_;
        Object obj;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '}') {
          ++pos_;
          out = Value(std::move(obj));
          return true;
        }
        while (true) {
          skip_ws();
          std::string key;
          if (!parse_string(key))
            return false;
          skip_ws();
          if (pos_ >= src_.size() || src_[pos_] != ':')
            return false;
          ++pos_;
          Value val;
          if (!parse_value(val, depth + 1))
            return false;
          obj[std::move(key)] = std::move(val);
          skip_ws();
          if (pos_ >= src_.size())
            return false;
          if (src_[pos_] == '}') {
            ++pos_;
            out = Value(std::move(obj));
            return true;
          }
          if (src_[pos_] != ',')
            return false;
          ++pos_;
        }
      }
      return parse_number(out);
    }
  };

  Type type_ = Type::Null;
  bool bool_val_ = false;
  int64_t int_val_ = 0;
  double double_val_ = 0.0;
  std::string str_val_;
  Array arr_val_;
  Object obj_val_;
};

}  // namespace json
}  // namespace rimeflow
