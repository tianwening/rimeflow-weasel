#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace rimeflow {
namespace settings {

// Hosts the shared offline appearance page inside a WebView2 controller.
// WebView2Loader.dll is resolved at runtime so builds with RIMEFLOW_BUILD=0
// and machines without the Evergreen runtime keep the native settings page.
class SharedSettingsWebView {
 public:
  using MessageHandler = std::function<void(const std::string&)>;
  using ReadyHandler = std::function<void()>;

  explicit SharedSettingsWebView(HWND parent);
  ~SharedSettingsWebView();

  SharedSettingsWebView(const SharedSettingsWebView&) = delete;
  SharedSettingsWebView& operator=(const SharedSettingsWebView&) = delete;

  // Validates the bundled artifact and starts WebView2 initialization.
  // Returns false when the artifact, loader or runtime is unavailable.
  bool Start(MessageHandler on_message, ReadyHandler on_ready);

  bool IsReady() const;
  void Show(const RECT& bounds);
  void Hide();
  void Resize(const RECT& bounds);
  void Focus();
  void NotifyRefresh();
  bool PostJson(const std::string& json);
  void Close();

  static std::wstring ArtifactDirectory();
  static bool LoadArtifact(std::string& html_utf8, std::string& error);

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
