#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include <algorithm>
#include <string>
#include <vector>

namespace rimeflow {
namespace settings {
namespace ui {

inline std::wstring Widen(const std::string& value) {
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
  MultiByteToWideChar(CP_UTF8, 0, value.data(),
                      static_cast<int>(value.size()), result.data(), length);
  return result;
}

inline std::string Narrow(const std::wstring& value) {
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
  WideCharToMultiByte(CP_UTF8, 0, value.data(),
                      static_cast<int>(value.size()), result.data(), length,
                      nullptr, nullptr);
  return result;
}

struct UiColors {
  COLORREF window;
  COLORREF sidebar;
  COLORREF card;
  COLORREF text;
  COLORREF secondary;
  COLORREF accent;
  COLORREF selected_fill;
  COLORREF hairline;
  COLORREF preview_bg;
  COLORREF success;
  COLORREF destructive;
  COLORREF field_bg;
  COLORREF switch_off;
  COLORREF hover;
  COLORREF control_bg;
  COLORREF disabled;
};

inline UiColors Colors(bool dark) {
  if (dark) {
    return {RGB(28, 30, 37),    RGB(24, 26, 32),   RGB(34, 37, 46),
            RGB(242, 244, 248), RGB(154, 161, 178), RGB(146, 172, 255),
            RGB(41, 52, 84),    RGB(52, 56, 70),    RGB(36, 39, 51),
            RGB(112, 209, 173), RGB(242, 97, 102),  RGB(42, 46, 57),
            RGB(75, 81, 96),    RGB(43, 47, 61),    RGB(38, 42, 54),
            RGB(110, 116, 130)};
  }
  return {RGB(255, 255, 255), RGB(246, 247, 249), RGB(255, 255, 255),
          RGB(25, 29, 41),    RGB(105, 112, 128),  RGB(55, 94, 226),
          RGB(234, 240, 255), RGB(230, 232, 238),  RGB(245, 247, 252),
          RGB(71, 166, 140),  RGB(201, 46, 54),    RGB(255, 255, 255),
          RGB(201, 206, 216), RGB(243, 245, 250),  RGB(243, 245, 250),
          RGB(160, 166, 178)};
}

inline int Scale(int value, UINT dpi) {
  return MulDiv(value, static_cast<int>(dpi), 96);
}

inline bool IsSystemDarkPreference() {
  DWORD data = 1;
  DWORD type = 0;
  DWORD size = sizeof(data);
  const LSTATUS status = RegGetValueW(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
      L"AppsUseLightTheme", RRF_RT_REG_DWORD, &type, &data, &size);
  return status == ERROR_SUCCESS && type == REG_DWORD && data == 0;
}

inline HFONT MakeFont(int pixel_height, int weight, bool mono = false) {
  LOGFONTW font = {};
  font.lfHeight = -std::max(1, pixel_height);
  font.lfWeight = weight;
  font.lfQuality = CLEARTYPE_QUALITY;
  wcscpy_s(font.lfFaceName,
           mono ? L"Consolas" : L"Microsoft YaHei UI");
  return CreateFontIndirectW(&font);
}

inline int TextWidth(HDC hdc,
                     const std::wstring& text,
                     int pixel_height,
                     int weight = FW_NORMAL) {
  HFONT font = MakeFont(pixel_height, weight);
  HGDIOBJ old = SelectObject(hdc, font);
  SIZE size = {};
  GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()),
                        &size);
  SelectObject(hdc, old);
  DeleteObject(font);
  return size.cx;
}

inline void Text(HDC hdc,
                 const std::wstring& value,
                 RECT rect,
                 int pixel_height,
                 COLORREF color,
                 UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                 int weight = FW_NORMAL,
                 bool mono = false) {
  if (value.empty()) {
    return;
  }
  HFONT font = MakeFont(pixel_height, weight, mono);
  HGDIOBJ old = SelectObject(hdc, font);
  const int old_mode = SetBkMode(hdc, TRANSPARENT);
  const COLORREF old_color = SetTextColor(hdc, color);
  DrawTextW(hdc, value.c_str(), static_cast<int>(value.size()), &rect,
            format | DT_NOPREFIX);
  SetTextColor(hdc, old_color);
  SetBkMode(hdc, old_mode);
  SelectObject(hdc, old);
  DeleteObject(font);
}

inline void FillRoundRect(HDC hdc,
                          RECT rect,
                          int radius,
                          COLORREF fill,
                          COLORREF border,
                          int border_width = 1,
                          bool dashed = false) {
  const int width = std::max(0, static_cast<int>(rect.right - rect.left));
  const int height = std::max(0, static_cast<int>(rect.bottom - rect.top));
  if (width <= 0 || height <= 0) {
    return;
  }
  const int diameter = std::max(0, std::min({radius * 2, width, height}));
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = nullptr;
  if (dashed) {
    LOGBRUSH lb = {BS_SOLID, border, 0};
    const DWORD styles[2] = {4, 3};
    pen = ExtCreatePen(PS_GEOMETRIC | PS_USERSTYLE | PS_ENDCAP_FLAT |
                           PS_JOIN_ROUND,
                       std::max(1, border_width), &lb, 2, styles);
  } else {
    pen = CreatePen(PS_SOLID, std::max(1, border_width), border);
  }
  HGDIOBJ old_brush = SelectObject(hdc, brush);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  RoundRect(hdc, rect.left, rect.top, rect.right, rect.bottom, diameter,
            diameter);
  SelectObject(hdc, old_pen);
  SelectObject(hdc, old_brush);
  DeleteObject(pen);
  DeleteObject(brush);
}

inline void FillRectColor(HDC hdc, RECT rect, COLORREF color) {
  HBRUSH brush = CreateSolidBrush(color);
  FillRect(hdc, &rect, brush);
  DeleteObject(brush);
}

inline void Hairline(HDC hdc, int x1, int x2, int y, COLORREF color) {
  RECT rect = {x1, y, x2, y + 1};
  FillRectColor(hdc, rect, color);
}

inline void Switch(HDC hdc,
                   RECT rect,
                   bool enabled,
                   bool on,
                   const UiColors& colors) {
  const int h = rect.bottom - rect.top;
  const int w = rect.right - rect.left;
  const int radius = h / 2;
  COLORREF fill = on ? colors.accent : colors.switch_off;
  if (!enabled) {
    fill = on ? RGB(165, 180, 220) : colors.hairline;
  }
  FillRoundRect(hdc, rect, radius, fill, fill, 1);
  const int knob = h - 4;
  const int x = on ? rect.right - knob - 2 : rect.left + 2;
  RECT knob_rect = {x, rect.top + 2, x + knob, rect.top + 2 + knob};
  FillRoundRect(hdc, knob_rect, knob / 2,
                enabled ? RGB(255, 255, 255) : RGB(236, 238, 243),
                enabled ? RGB(228, 232, 240) : RGB(220, 223, 230), 1);
}

inline void TriCheckbox(HDC hdc,
                        RECT rect,
                        int state,
                        bool enabled,
                        const UiColors& colors) {
  const COLORREF fill =
      state == 0 ? (enabled ? colors.card : colors.control_bg)
                 : (enabled ? colors.accent : RGB(165, 180, 220));
  const COLORREF border =
      state == 0 ? colors.hairline : fill;
  FillRoundRect(hdc, rect, Scale(4, 96), fill, border, 1);
  const int stroke =
      std::max(2, static_cast<int>((rect.bottom - rect.top) / 7));
  HPEN pen = CreatePen(PS_SOLID, stroke, RGB(255, 255, 255));
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  if (state == 1) {
    const int cx = (rect.left + rect.right) / 2;
    const int cy = (rect.top + rect.bottom) / 2;
    const int dx = (rect.right - rect.left) / 4;
    const int dy = (rect.bottom - rect.top) / 4;
    MoveToEx(hdc, cx - dx, cy + 1, nullptr);
    LineTo(hdc, cx - 1, cy + dy);
    LineTo(hdc, cx + dx, cy - dy);
  } else if (state == 2) {
    const int y = (rect.top + rect.bottom) / 2;
    MoveToEx(hdc, rect.left + (rect.right - rect.left) / 4, y, nullptr);
    LineTo(hdc, rect.right - (rect.right - rect.left) / 4, y);
  }
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
}

inline void CheckIcon(HDC hdc,
                      RECT rect,
                      COLORREF color,
                      int stroke = 2) {
  HPEN pen = CreatePen(PS_SOLID, stroke, color);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  const int cx = (rect.left + rect.right) / 2;
  const int cy = (rect.top + rect.bottom) / 2;
  const int dx = (rect.right - rect.left) * 2 / 5;
  const int dy = (rect.bottom - rect.top) * 2 / 5;
  MoveToEx(hdc, cx - dx / 2, cy, nullptr);
  LineTo(hdc, cx - 1, cy + dy / 2);
  LineTo(hdc, cx + dx, cy - dy / 2);
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
}

inline void Chevron(HDC hdc,
                    RECT rect,
                    COLORREF color,
                    bool down,
                    bool right = false) {
  HPEN pen = CreatePen(PS_SOLID, 2, color);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  const int cx = (rect.left + rect.right) / 2;
  const int cy = (rect.top + rect.bottom) / 2;
  if (right) {
    MoveToEx(hdc, cx - 2, cy - 4, nullptr);
    LineTo(hdc, cx + 2, cy);
    LineTo(hdc, cx - 2, cy + 4);
  } else if (down) {
    MoveToEx(hdc, cx - 4, cy - 2, nullptr);
    LineTo(hdc, cx, cy + 2);
    LineTo(hdc, cx + 4, cy - 2);
  } else {
    MoveToEx(hdc, cx - 2, cy - 4, nullptr);
    LineTo(hdc, cx + 2, cy);
    LineTo(hdc, cx - 2, cy + 4);
  }
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
}

}  // namespace ui
}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
