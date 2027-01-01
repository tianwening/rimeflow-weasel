#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "RimeFlowSettingsWebView.h"

#include <objbase.h>
#include <WebView2.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <utility>
#include <vector>

#include "RimeFlowJson.h"
#include "RimeFlowSettingsTheme.h"

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")

namespace rimeflow {
namespace settings {

namespace {

constexpr size_t kMaxArtifactBytes = 4 * 1024 * 1024;
constexpr size_t kMaxManifestBytes = 64 * 1024;

using CreateEnvironmentWithOptionsFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browser_executable_folder,
    PCWSTR user_data_folder,
    ICoreWebView2EnvironmentOptions* options,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* handler);

struct SharedWebViewState {
  HWND parent_hwnd = nullptr;
  std::atomic<bool> closed{false};
  bool starting = false;
  bool ready = false;
  bool failed = false;
  bool visible = false;
  RECT bounds = {0, 0, 0, 0};

  HMODULE loader_module = nullptr;
  ICoreWebView2Environment* environment = nullptr;
  ICoreWebView2Controller* controller = nullptr;
  ICoreWebView2* webview = nullptr;
  EventRegistrationToken message_token = {};
  bool has_message_token = false;
  EventRegistrationToken new_window_token = {};
  bool has_new_window_token = false;

  std::wstring html;
  std::function<void(const std::string&)> on_message;
  std::function<void()> on_ready;
};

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

bool ReadWholeRegularFile(const std::filesystem::path& path,
                          size_t max_bytes,
                          std::string& data,
                          std::string& error) {
  data.clear();
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    error = "文件不存在";
    return false;
  }
  if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
      0) {
    error = "不是可读取的普通文件";
    return false;
  }
  HANDLE file = CreateFileW(
      path.c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法打开文件";
    return false;
  }
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
      static_cast<uint64_t>(size.QuadPart) > max_bytes) {
    CloseHandle(file);
    error = "文件大小异常";
    return false;
  }
  data.resize(static_cast<size_t>(size.QuadPart));
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD read = 0;
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(data.size() - offset, 1u << 20));
    if (!ReadFile(file, data.data() + offset, chunk, &read, nullptr) ||
        read == 0) {
      CloseHandle(file);
      data.clear();
      error = "读取文件失败";
      return false;
    }
    offset += read;
  }
  CloseHandle(file);
  return true;
}

std::wstring DefaultUserDataFolder() {
  wchar_t buffer[MAX_PATH] = {};
  const DWORD length =
      GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return {};
  }
  return (std::filesystem::path(buffer) / L"RimeFlow" / L"WebView2").wstring();
}

void ConfigureWebView(const std::shared_ptr<SharedWebViewState>& state);

class EnvironmentCompletedHandler
    : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
 public:
  explicit EnvironmentCompletedHandler(
      std::shared_ptr<SharedWebViewState> state)
      : state_(std::move(state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) {
      return E_POINTER;
    }
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(
            riid,
            IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)) {
      *ppv = static_cast<
          ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(ref_.fetch_add(1) + 1);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const long count = ref_.fetch_sub(1) - 1;
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE Invoke(
      HRESULT error_code,
      ICoreWebView2Environment* environment) override;

 private:
  std::atomic<long> ref_{1};
  std::shared_ptr<SharedWebViewState> state_;
};

class ControllerCompletedHandler
    : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
 public:
  explicit ControllerCompletedHandler(
      std::shared_ptr<SharedWebViewState> state)
      : state_(std::move(state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) {
      return E_POINTER;
    }
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(
            riid,
            IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)) {
      *ppv = static_cast<
          ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(ref_.fetch_add(1) + 1);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const long count = ref_.fetch_sub(1) - 1;
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE Invoke(
      HRESULT error_code,
      ICoreWebView2Controller* controller) override;

 private:
  std::atomic<long> ref_{1};
  std::shared_ptr<SharedWebViewState> state_;
};

class WebMessageHandler : public ICoreWebView2WebMessageReceivedEventHandler {
 public:
  explicit WebMessageHandler(std::shared_ptr<SharedWebViewState> state)
      : state_(std::move(state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) {
      return E_POINTER;
    }
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2WebMessageReceivedEventHandler)) {
      *ppv =
          static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(ref_.fetch_add(1) + 1);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const long count = ref_.fetch_sub(1) - 1;
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE Invoke(
      ICoreWebView2* sender,
      ICoreWebView2WebMessageReceivedEventArgs* args) override {
    (void)sender;
    if (!args || state_->closed.load() || !state_->ready) {
      return S_OK;
    }
    LPWSTR raw = nullptr;
    if (FAILED(args->TryGetWebMessageAsString(&raw)) || !raw) {
      raw = nullptr;
      if (FAILED(args->get_WebMessageAsJson(&raw)) || !raw) {
        return S_OK;
      }
    }
    const std::wstring text(raw);
    CoTaskMemFree(raw);
    const auto callback = state_->on_message;
    if (callback) {
      callback(WideToUtf8(text));
    }
    return S_OK;
  }

 private:
  std::atomic<long> ref_{1};
  std::shared_ptr<SharedWebViewState> state_;
};

class NewWindowHandler : public ICoreWebView2NewWindowRequestedEventHandler {
 public:
  explicit NewWindowHandler(std::shared_ptr<SharedWebViewState> state)
      : state_(std::move(state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) {
      return E_POINTER;
    }
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2NewWindowRequestedEventHandler)) {
      *ppv = static_cast<ICoreWebView2NewWindowRequestedEventHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(ref_.fetch_add(1) + 1);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const long count = ref_.fetch_sub(1) - 1;
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE Invoke(
      ICoreWebView2* sender,
      ICoreWebView2NewWindowRequestedEventArgs* args) override {
    (void)sender;
    if (args) {
      args->put_Handled(TRUE);
    }
    return S_OK;
  }

 private:
  std::atomic<long> ref_{1};
  std::shared_ptr<SharedWebViewState> state_;
};

void ConfigureWebView(const std::shared_ptr<SharedWebViewState>& state) {
  ICoreWebView2* webview = state->webview;
  if (!webview) {
    return;
  }
  ICoreWebView2Settings* settings = nullptr;
  if (SUCCEEDED(webview->get_Settings(&settings)) && settings) {
    settings->put_IsScriptEnabled(TRUE);
    settings->put_AreDefaultScriptDialogsEnabled(FALSE);
    settings->put_IsWebMessageEnabled(TRUE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    settings->put_IsBuiltInErrorPageEnabled(FALSE);
    settings->Release();
  }
  auto* message_handler = new WebMessageHandler(state);
  if (SUCCEEDED(webview->add_WebMessageReceived(message_handler,
                                                &state->message_token))) {
    state->has_message_token = true;
  }
  message_handler->Release();
  auto* new_window_handler = new NewWindowHandler(state);
  if (SUCCEEDED(webview->add_NewWindowRequested(
          new_window_handler, &state->new_window_token))) {
    state->has_new_window_token = true;
  }
  new_window_handler->Release();
}

HRESULT EnvironmentCompletedHandler::Invoke(
    HRESULT error_code,
    ICoreWebView2Environment* environment) {
  const auto state = state_;
  if (!environment || FAILED(error_code)) {
    state->starting = false;
    state->failed = true;
    return S_OK;
  }
  if (state->closed.load()) {
    return S_OK;
  }
  environment->AddRef();
  state->environment = environment;
  auto* controller_handler = new ControllerCompletedHandler(state);
  const HRESULT hr = environment->CreateCoreWebView2Controller(
      state->parent_hwnd, controller_handler);
  controller_handler->Release();
  if (FAILED(hr)) {
    state->starting = false;
    state->failed = true;
  }
  return S_OK;
}

HRESULT ControllerCompletedHandler::Invoke(
    HRESULT error_code,
    ICoreWebView2Controller* controller) {
  const auto state = state_;
  if (!controller || FAILED(error_code)) {
    state->starting = false;
    state->failed = true;
    return S_OK;
  }
  if (state->closed.load()) {
    return S_OK;
  }
  controller->AddRef();
  state->controller = controller;
  if (FAILED(controller->get_CoreWebView2(&state->webview)) ||
      !state->webview) {
    state->starting = false;
    state->failed = true;
    return S_OK;
  }
  ConfigureWebView(state);
  controller->put_IsVisible(FALSE);
  if (state->bounds.right > state->bounds.left &&
      state->bounds.bottom > state->bounds.top) {
    controller->put_Bounds(state->bounds);
  }
  state->starting = false;
  state->ready = true;
  if (!state->html.empty()) {
    state->webview->NavigateToString(state->html.c_str());
  }
  if (state->on_ready) {
    const auto callback = state->on_ready;
    callback();
  }
  return S_OK;
}

}  // namespace

struct SharedSettingsWebView::State : SharedWebViewState {};

std::wstring SharedSettingsWebView::ArtifactDirectory() {
  return (SettingsSharedDataPath() / L"settings-ui" / L"v1").wstring();
}

bool SharedSettingsWebView::LoadArtifact(std::string& html_utf8,
                                         std::string& error) {
  const std::filesystem::path directory(ArtifactDirectory());
  std::string manifest_text;
  if (!ReadWholeRegularFile(directory / L"index.html", kMaxArtifactBytes,
                            html_utf8, error)) {
    return false;
  }
  if (!ReadWholeRegularFile(directory / L"manifest.json", kMaxManifestBytes,
                            manifest_text, error)) {
    return false;
  }
  json::Value manifest;
  if (!json::Value::parse(manifest_text, manifest) || !manifest.is_object()) {
    error = "共享外观清单解析失败";
    return false;
  }
  if (manifest.get_int("schemaVersion", 0) != 1) {
    error = "共享外观清单版本不受支持";
    return false;
  }
  if (manifest.get_string("artifact") != "index.html") {
    error = "共享外观清单产物名称不匹配";
    return false;
  }
  const int64_t expected_bytes = manifest.get_int("bytes", -1);
  if (expected_bytes < 0 ||
      static_cast<size_t>(expected_bytes) != html_utf8.size()) {
    error = "共享外观产物大小不匹配";
    return false;
  }
  std::string expected_sha = manifest.get_string("sha256");
  std::transform(expected_sha.begin(), expected_sha.end(),
                 expected_sha.begin(), [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  if (expected_sha.size() != 64 || Sha256Hex(html_utf8) != expected_sha) {
    error = "共享外观产物摘要不匹配";
    return false;
  }
  return true;
}

SharedSettingsWebView::SharedSettingsWebView(HWND parent)
    : state_(std::make_shared<State>()) {
  state_->parent_hwnd = parent;
}

SharedSettingsWebView::~SharedSettingsWebView() { Close(); }

bool SharedSettingsWebView::Start(MessageHandler on_message,
                                  ReadyHandler on_ready) {
  if (!state_ || state_->starting || state_->ready) {
    return state_ && (state_->starting || state_->ready);
  }
  std::string html;
  std::string error;
  if (!LoadArtifact(html, error)) {
    state_->failed = true;
    return false;
  }
  state_->html = Utf8ToWide(html);

  wchar_t module_path[MAX_PATH] = {};
  if (GetModuleFileNameW(nullptr, module_path, MAX_PATH) == 0) {
    state_->failed = true;
    return false;
  }
  const std::filesystem::path loader_path =
      std::filesystem::path(module_path).remove_filename() /
      L"WebView2Loader.dll";
  HMODULE loader = LoadLibraryW(loader_path.c_str());
  if (!loader) {
    state_->failed = true;
    return false;
  }
  const auto create_environment =
      reinterpret_cast<CreateEnvironmentWithOptionsFn>(
          reinterpret_cast<void*>(GetProcAddress(
              loader, "CreateCoreWebView2EnvironmentWithOptions")));
  if (!create_environment) {
    FreeLibrary(loader);
    state_->failed = true;
    return false;
  }
  state_->loader_module = loader;
  state_->on_message = std::move(on_message);
  state_->on_ready = std::move(on_ready);
  state_->starting = true;

  const std::wstring user_data_folder = DefaultUserDataFolder();
  auto* handler = new EnvironmentCompletedHandler(state_);
  const HRESULT hr = create_environment(
      nullptr, user_data_folder.empty() ? nullptr : user_data_folder.c_str(),
      nullptr, handler);
  handler->Release();
  if (FAILED(hr)) {
    state_->starting = false;
    state_->failed = true;
    return false;
  }
  return true;
}

bool SharedSettingsWebView::IsReady() const {
  return state_ && state_->ready && !state_->closed.load();
}

void SharedSettingsWebView::Show(const RECT& bounds) {
  if (!state_ || !state_->controller || state_->closed.load()) {
    return;
  }
  state_->bounds = bounds;
  state_->controller->put_Bounds(bounds);
  state_->controller->put_IsVisible(TRUE);
  state_->visible = true;
}

void SharedSettingsWebView::Hide() {
  if (!state_ || !state_->controller || state_->closed.load()) {
    return;
  }
  state_->controller->put_IsVisible(FALSE);
  state_->visible = false;
}

void SharedSettingsWebView::Resize(const RECT& bounds) {
  if (!state_) {
    return;
  }
  state_->bounds = bounds;
  if (state_->controller && state_->visible && !state_->closed.load()) {
    state_->controller->put_Bounds(bounds);
  }
}

void SharedSettingsWebView::Focus() {
  if (!state_ || !state_->controller || state_->closed.load()) {
    return;
  }
  state_->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void SharedSettingsWebView::NotifyRefresh() {
  PostJson("{\"event\":\"refresh\"}");
}

bool SharedSettingsWebView::PostJson(const std::string& json) {
  if (!state_ || !state_->webview || state_->closed.load()) {
    return false;
  }
  const std::wstring wide = Utf8ToWide(json);
  return SUCCEEDED(state_->webview->PostWebMessageAsJson(wide.c_str()));
}

void SharedSettingsWebView::Close() {
  if (!state_) {
    return;
  }
  const auto state = state_;
  state->closed.store(true);
  state->on_message = nullptr;
  state->on_ready = nullptr;
  if (state->webview) {
    if (state->has_message_token) {
      state->webview->remove_WebMessageReceived(state->message_token);
    }
    if (state->has_new_window_token) {
      state->webview->remove_NewWindowRequested(state->new_window_token);
    }
    state->webview->Release();
    state->webview = nullptr;
  }
  if (state->controller) {
    state->controller->Close();
    state->controller->Release();
    state->controller = nullptr;
  }
  if (state->environment) {
    state->environment->Release();
    state->environment = nullptr;
  }
  if (state->loader_module) {
    FreeLibrary(state->loader_module);
    state->loader_module = nullptr;
  }
  state_.reset();
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
