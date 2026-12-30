#pragma once

#ifdef RIMEFLOW_BUILD

#include <RimeFlowAppRules.h>
#include <windows.h>

#include <string>
#include <vector>

class AppRulesDialog {
 public:
  INT_PTR DoModal(HWND parent);

 private:
  struct AppCandidate {
    std::wstring app_id;
    std::wstring label;
  };

  static INT_PTR CALLBACK DialogProc(HWND hwnd,
                                     UINT message,
                                     WPARAM w_param,
                                     LPARAM l_param);

  INT_PTR OnInit();
  void OnCommand(UINT id, UINT code);
  void PopulateApplications();
  void RefreshList();
  void OnAddOrUpdate();
  void OnClearOverride();
  void OnDelete();
  void OnAccept();
  HWND CreateControl(LPCWSTR class_name,
                     LPCWSTR text,
                     DWORD style,
                     DWORD extended_style,
                     int x,
                     int y,
                     int width,
                     int height,
                     int id);
  int SelectedListIndex() const;
  void SetStatus(const wchar_t* text);

  HWND hwnd_ = nullptr;
  HWND enabled_checkbox_ = nullptr;
  HWND default_combo_ = nullptr;
  HWND app_combo_ = nullptr;
  HWND mode_combo_ = nullptr;
  HWND add_button_ = nullptr;
  HWND list_view_ = nullptr;
  HWND clear_button_ = nullptr;
  HWND delete_button_ = nullptr;
  HWND status_label_ = nullptr;

  bool english_ = false;
  rimeflow::AppRulesStore store_;
  std::vector<AppCandidate> candidates_;
  std::vector<rimeflow::AppRuleEntry> entries_;
};

#endif  // RIMEFLOW_BUILD
