#pragma once

#include <windows.h>
#include <winhttp.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace rimeflow {
namespace sync {

struct HttpResponseData {
  uint16_t status = 0;
  std::string body;
  DWORD win32_error = 0;
};

struct ParsedUrl {
  bool is_secure = false;
  std::wstring host;
  INTERNET_PORT port = 0;
  std::wstring path_and_query;
};

inline std::wstring Utf8ToWide(const std::string& input) {
  if (input.empty()) {
    return L"";
  }
  int needed = MultiByteToWideChar(CP_UTF8, 0, input.data(),
                                   static_cast<int>(input.size()), nullptr, 0);
  if (needed <= 0) {
    return L"";
  }
  std::wstring output(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
                      output.data(), needed);
  return output;
}

inline std::string WideToUtf8(const std::wstring& input) {
  if (input.empty()) {
    return "";
  }
  int needed = WideCharToMultiByte(CP_UTF8, 0, input.data(),
                                   static_cast<int>(input.size()), nullptr, 0,
                                   nullptr, nullptr);
  if (needed <= 0) {
    return "";
  }
  std::string output(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
                      output.data(), needed, nullptr, nullptr);
  return output;
}

inline bool ParseHttpOrWsUrl(const std::string& raw_url, ParsedUrl& out) {
  std::string normalized = raw_url;
  bool is_ws = false;
  if (normalized.rfind("wss://", 0) == 0) {
    normalized.replace(0, 6, "https://");
    is_ws = true;
  } else if (normalized.rfind("ws://", 0) == 0) {
    normalized.replace(0, 5, "http://");
    is_ws = true;
  }
  (void)is_ws;

  std::wstring wide_url = Utf8ToWide(normalized);
  URL_COMPONENTS comps{};
  comps.dwStructSize = sizeof(comps);
  comps.dwSchemeLength = static_cast<DWORD>(-1);
  comps.dwHostNameLength = static_cast<DWORD>(-1);
  comps.dwUrlPathLength = static_cast<DWORD>(-1);
  comps.dwExtraInfoLength = static_cast<DWORD>(-1);

  if (!WinHttpCrackUrl(wide_url.c_str(), static_cast<DWORD>(wide_url.size()), 0,
                       &comps)) {
    return false;
  }
  if (comps.nScheme != INTERNET_SCHEME_HTTP &&
      comps.nScheme != INTERNET_SCHEME_HTTPS) {
    return false;
  }
  if (!comps.lpszHostName || comps.dwHostNameLength == 0) {
    return false;
  }
  out.is_secure = (comps.nScheme == INTERNET_SCHEME_HTTPS);
  out.host.assign(comps.lpszHostName, comps.dwHostNameLength);
  out.port = comps.nPort;
  out.path_and_query.clear();
  if (comps.lpszUrlPath && comps.dwUrlPathLength > 0) {
    out.path_and_query.assign(comps.lpszUrlPath, comps.dwUrlPathLength);
  } else {
    out.path_and_query = L"/";
  }
  if (comps.lpszExtraInfo && comps.dwExtraInfoLength > 0) {
    out.path_and_query.append(comps.lpszExtraInfo, comps.dwExtraInfoLength);
  }
  return true;
}

class WinHttpSessionHandle {
 public:
  WinHttpSessionHandle() = default;
  explicit WinHttpSessionHandle(HINTERNET handle) : handle_(handle) {}
  ~WinHttpSessionHandle() { Reset(); }

  WinHttpSessionHandle(const WinHttpSessionHandle&) = delete;
  WinHttpSessionHandle& operator=(const WinHttpSessionHandle&) = delete;

  WinHttpSessionHandle(WinHttpSessionHandle&& other) noexcept
      : handle_(other.handle_) {
    other.handle_ = nullptr;
  }
  WinHttpSessionHandle& operator=(WinHttpSessionHandle&& other) noexcept {
    if (this != &other) {
      Reset();
      handle_ = other.handle_;
      other.handle_ = nullptr;
    }
    return *this;
  }

  void Reset(HINTERNET next = nullptr) {
    if (handle_) {
      WinHttpCloseHandle(handle_);
    }
    handle_ = next;
  }

  HINTERNET get() const { return handle_; }
  explicit operator bool() const { return handle_ != nullptr; }

 private:
  HINTERNET handle_ = nullptr;
};

inline WinHttpSessionHandle OpenWinHttpSession() {
  HINTERNET h = WinHttpOpen(L"RimeFlow-Weasel/1.0",
                            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!h) {
    h = WinHttpOpen(L"RimeFlow-Weasel/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (h) {
    WinHttpSetTimeouts(h, 10000, 10000, 15000, 15000);
  }
  return WinHttpSessionHandle(h);
}

inline HttpResponseData ExecuteWinHttpRequest(
    const std::string& method,
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string* body) {
  HttpResponseData result{};
  ParsedUrl parsed{};
  if (!ParseHttpOrWsUrl(url, parsed)) {
    result.win32_error = ERROR_WINHTTP_INVALID_URL;
    return result;
  }

  WinHttpSessionHandle session = OpenWinHttpSession();
  if (!session) {
    result.win32_error = GetLastError();
    return result;
  }

  WinHttpSessionHandle connect(
      WinHttpConnect(session.get(), parsed.host.c_str(), parsed.port, 0));
  if (!connect) {
    result.win32_error = GetLastError();
    return result;
  }

  std::wstring wmethod = Utf8ToWide(method);
  DWORD flags = parsed.is_secure ? WINHTTP_FLAG_SECURE : 0;
  WinHttpSessionHandle request(WinHttpOpenRequest(
      connect.get(), wmethod.c_str(), parsed.path_and_query.c_str(), nullptr,
      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
  if (!request) {
    result.win32_error = GetLastError();
    return result;
  }

  DWORD disable_redirects = WINHTTP_DISABLE_REDIRECTS;
  WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE,
                   &disable_redirects, sizeof(disable_redirects));

  bool has_accept = false;
  bool has_content_type = false;
  std::wstring header_block;
  for (const auto& kv : headers) {
    if (_stricmp(kv.first.c_str(), "Accept") == 0) {
      has_accept = true;
    }
    if (_stricmp(kv.first.c_str(), "Content-Type") == 0) {
      has_content_type = true;
    }
    header_block.append(Utf8ToWide(kv.first));
    header_block.append(L": ");
    header_block.append(Utf8ToWide(kv.second));
    header_block.append(L"\r\n");
  }
  if (!has_accept) {
    header_block.append(L"Accept: application/json\r\n");
  }
  if (body != nullptr && !has_content_type) {
    header_block.append(L"Content-Type: application/json; charset=utf-8\r\n");
  }

  LPVOID body_ptr =
      (body != nullptr && !body->empty())
          ? const_cast<char*>(body->data())
          : WINHTTP_NO_REQUEST_DATA;
  DWORD body_len =
      (body != nullptr) ? static_cast<DWORD>(body->size()) : 0;

  if (!WinHttpSendRequest(
          request.get(),
          header_block.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                               : header_block.c_str(),
          header_block.empty() ? 0 : static_cast<DWORD>(header_block.size()),
          body_ptr, body_len, body_len, 0)) {
    result.win32_error = GetLastError();
    return result;
  }

  if (!WinHttpReceiveResponse(request.get(), nullptr)) {
    result.win32_error = GetLastError();
    return result;
  }

  DWORD status_code = 0;
  DWORD status_size = sizeof(status_code);
  if (!WinHttpQueryHeaders(
          request.get(),
          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
          WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &status_size,
          WINHTTP_NO_HEADER_INDEX)) {
    result.win32_error = GetLastError();
    return result;
  }
  result.status = static_cast<uint16_t>(status_code);

  constexpr size_t kMaxResponseBytes = 4 * 1024 * 1024;
  while (result.body.size() < kMaxResponseBytes) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(request.get(), &avail)) {
      result.win32_error = GetLastError();
      return result;
    }
    if (avail == 0) {
      break;
    }
    size_t to_read = avail;
    if (result.body.size() + to_read > kMaxResponseBytes) {
      to_read = kMaxResponseBytes - result.body.size();
    }
    std::string chunk(to_read, '\0');
    DWORD read_bytes = 0;
    if (!WinHttpReadData(request.get(), chunk.data(),
                         static_cast<DWORD>(to_read), &read_bytes)) {
      result.win32_error = GetLastError();
      return result;
    }
    if (read_bytes == 0) {
      break;
    }
    result.body.append(chunk.data(), read_bytes);
  }
  return result;
}

class WinHttpWebSocket {
 public:
  WinHttpWebSocket() = default;
  ~WinHttpWebSocket() { Close(); }

  WinHttpWebSocket(const WinHttpWebSocket&) = delete;
  WinHttpWebSocket& operator=(const WinHttpWebSocket&) = delete;

  bool Connect(const std::string& ws_url, DWORD& error_out) {
    Close();
    error_out = 0;
    ParsedUrl parsed{};
    if (!ParseHttpOrWsUrl(ws_url, parsed)) {
      error_out = ERROR_WINHTTP_INVALID_URL;
      return false;
    }

    session_ = OpenWinHttpSession();
    if (!session_) {
      error_out = GetLastError();
      return false;
    }
    // Long receive timeout for idle WebSocket; ping thread keeps connection alive.
    WinHttpSetTimeouts(session_.get(), 10000, 10000, 15000, 65000);

    connect_.Reset(
        WinHttpConnect(session_.get(), parsed.host.c_str(), parsed.port, 0));
    if (!connect_) {
      error_out = GetLastError();
      Close();
      return false;
    }

    DWORD flags = parsed.is_secure ? WINHTTP_FLAG_SECURE : 0;
    WinHttpSessionHandle req(WinHttpOpenRequest(
        connect_.get(), L"GET", parsed.path_and_query.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!req) {
      error_out = GetLastError();
      Close();
      return false;
    }

    if (!WinHttpSetOption(req.get(), WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,
                          nullptr, 0)) {
      error_out = GetLastError();
      Close();
      return false;
    }

    if (!WinHttpSendRequest(req.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.get(), nullptr)) {
      error_out = GetLastError();
      Close();
      return false;
    }

    HINTERNET ws = WinHttpWebSocketCompleteUpgrade(req.get(), 0);
    if (!ws) {
      error_out = GetLastError();
      Close();
      return false;
    }
    websocket_.Reset(ws);
    return true;
  }

  bool SendText(const std::string& text) {
    if (!websocket_) {
      return false;
    }
    DWORD err = WinHttpWebSocketSend(
        websocket_.get(), WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        const_cast<char*>(text.data()), static_cast<DWORD>(text.size()));
    return err == NO_ERROR;
  }

  // Returns true if a complete UTF-8 message was received.
  // Returns false on close or error; `timed_out` is true if receive timed out.
  bool ReceiveText(std::string& message_out, bool& timed_out) {
    message_out.clear();
    timed_out = false;
    if (!websocket_) {
      return false;
    }

    constexpr size_t kMaxFrameBytes = 1024 * 1024;
    std::vector<char> buffer(16384);
    while (message_out.size() < kMaxFrameBytes) {
      DWORD bytes_read = 0;
      WINHTTP_WEB_SOCKET_BUFFER_TYPE buf_type =
          WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE;
      DWORD err = WinHttpWebSocketReceive(
          websocket_.get(), buffer.data(), static_cast<DWORD>(buffer.size()),
          &bytes_read, &buf_type);
      if (err == ERROR_WINHTTP_TIMEOUT) {
        if (message_out.empty()) {
          timed_out = true;
        }
        return false;
      }
      if (err != NO_ERROR) {
        return false;
      }
      if (buf_type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
        return false;
      }
      if (buf_type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE) {
        message_out.append(buffer.data(), bytes_read);
        continue;
      }
      if (buf_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
        message_out.append(buffer.data(), bytes_read);
        return true;
      }
      return false;
    }
    return false;
  }

  void Close() {
    if (websocket_) {
      WinHttpWebSocketClose(websocket_.get(),
                            WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr,
                            0);
      websocket_.Reset();
    }
    connect_.Reset();
    session_.Reset();
  }

  bool IsOpen() const { return static_cast<bool>(websocket_); }

 private:
  WinHttpSessionHandle session_;
  WinHttpSessionHandle connect_;
  WinHttpSessionHandle websocket_;
};

}  // namespace sync
}  // namespace rimeflow
