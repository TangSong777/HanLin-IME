#include "CandidateMenu.h"
#include "Transport.h"

#include <windowsx.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace hanlin {
namespace {
constexpr wchar_t kClass[] = L"HanLinCandidateMenu";
// Commands are part of the wire format. Never derive them from the row
// number: corrections and the pin picker have different layouts.
struct MenuAction {
  unsigned command;
  const wchar_t* label;
};
constexpr MenuAction kActions[] = {
    {7, L"记住此纠错"}, {6, L"本次忽略纠错"},
    {5, L"固定位置"}, {1, L"提高优先级"}, {2, L"降低优先级"},
    {4, L"恢复默认排序"}, {3, L"移除此候选"}};
constexpr int kCorrectionRows = 2;
constexpr int kActionCount = static_cast<int>(std::size(kActions));
constexpr int kRow = 30;
constexpr int kPadding = 5;
constexpr int kInset = 16;
constexpr UINT kDetailFormat = DT_WORDBREAK | DT_NOPREFIX | DT_NOFULLWIDTHCHARBREAK;

// The panel cannot capture the mouse without taking focus from the editor.
// Observe button presses only while the menu exists. Leave any existing raw
// mouse target in this process alone and never suppress normal mouse messages.
bool SetClickTarget(HWND window, bool enable) {
  UINT count = 0;
  if (GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE)) != 0) return false;
  std::vector<RAWINPUTDEVICE> targets(count);
  if (count && GetRegisteredRawInputDevices(targets.data(), &count, sizeof(RAWINPUTDEVICE)) != targets.size())
    return false;
  const auto current = std::find_if(targets.begin(), targets.end(), [](const RAWINPUTDEVICE& device) {
    return device.usUsagePage == 1 && device.usUsage == 2;
  });
  if (enable && current != targets.end()) return false;
  if (!enable && (current == targets.end() || current->hwndTarget != window)) return false;
  const DWORD flags = enable ? RIDEV_INPUTSINK : RIDEV_REMOVE;
  RAWINPUTDEVICE mouse{1, 2, flags, enable ? window : nullptr};
  return RegisterRawInputDevices(&mouse, 1, sizeof(mouse)) != FALSE;
}

bool IsButtonPress(LPARAM data) {
  RAWINPUT input{};
  UINT size = sizeof(input);
  if (GetRawInputData(reinterpret_cast<HRAWINPUT>(data), RID_INPUT, &input, &size,
                      sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return false;
  constexpr USHORT buttons = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN |
                            RI_MOUSE_MIDDLE_BUTTON_DOWN;
  return input.header.dwType == RIM_TYPEMOUSE && (input.data.mouse.usButtonFlags & buttons);
}
}  // namespace

CandidateMenu::~CandidateMenu() { Close(); }

// Keep spelling guidance out of both the SSF and the standard text layout.
// Other comments (symbol names, reverse lookups and readings) stay inline.
bool CandidateMenu::IsDetail(const State& state, size_t index) {
  if (index >= state.candidates.size()) return false;
  const auto& comment = state.candidates[index].comment;
  if (index < kMaxCandidates && (state.correction_mask & (uint64_t{1} << index))) return true;
  if (comment.empty()) return false;
  return (comment.front() == L'~' && comment.size() > 1) ||
         comment.rfind(L"纠音 ", 0) == 0 || comment.rfind(L"补全 ", 0) == 0 ||
         comment.rfind(L"纠错 ", 0) == 0;
}

void CandidateMenu::Update(const State& state) {
  Close();
  entries_.clear();
  preedit_ = state.preedit;
  for (size_t i = 0; i < state.candidates.size() && i < kMaxCandidates; ++i) {
    const bool corrected = (state.correction_mask & (uint64_t{1} << i)) != 0;
    auto& entry = entries_.emplace_back();
    entry.corrected = corrected;
    entry.text = state.candidates[i].text;
    if (IsDetail(state, i)) {
      const auto& comment = state.candidates[i].comment;
      entry.detail = !comment.empty() && comment.front() == L'~'
          ? L"补全  " + comment.substr(1) : comment;
    }
  }
}

void CandidateMenu::Show(HWND panel, POINT anchor, size_t index,
                         std::function<void(unsigned)> on_select) {
  Close();
  if (index >= entries_.size()) return;
  const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(panel, GWLP_HINSTANCE));
  WNDCLASSW cls{};
  cls.hInstance = instance;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
  foreground_ = GetForegroundWindow();
  dpi_ = GetDpiForWindow(panel);
  if (!dpi_) dpi_ = 96;
  anchor_ = anchor;
  hover_ = pressed_ = -1;
  pins_ = false;
  selected_ = index;
  on_select_ = std::move(on_select);
  const auto menu_font = [this](int pixels) {
    return CreateFontW(-Scale(pixels), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"SimSun");
  };
  font_ = menu_font(14);
  title_font_ = menu_font(17);
  detail_font_ = menu_font(13);
  if (!CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClass,
                       L"候选词排序菜单", WS_POPUP, 0, 0, 0, 0, panel, nullptr,
                       instance, this)) {
    Close();
    return;
  }
  DWORD light = 1;
  DWORD size = sizeof(light);
  dark_ = RegGetValueW(HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
      L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS && !light;
  MeasureHeader();
  Place();
}

// Only the standalone host can opt in. An embedded panel must never alter
// the editor process's raw input registrations.
void CandidateMenu::WatchOutsideClicks() {
  if (window_ && !watching_clicks_) watching_clicks_ = SetClickTarget(window_, true);
}

void CandidateMenu::CheckForeground() {
  if (window_ && foreground_ != GetForegroundWindow()) Close();
}

void CandidateMenu::Close() {
  if (window_) {
    const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window_, GWLP_HINSTANCE));
    DestroyWindow(window_);
    UnregisterClassW(kClass, instance);
  }
  if (font_) DeleteObject(std::exchange(font_, nullptr));
  if (title_font_) DeleteObject(std::exchange(title_font_, nullptr));
  if (detail_font_) DeleteObject(std::exchange(detail_font_, nullptr));
  on_select_ = {};
}

int CandidateMenu::ActionCount() const {
  return entries_[selected_].corrected ? kActionCount : kActionCount - kCorrectionRows;
}

int CandidateMenu::HeaderHeight() const {
  return Scale(38) + (preedit_.empty() ? 0 : Scale(20)) + detail_height_;
}

void CandidateMenu::MeasureHeader() {
  const auto& entry = entries_[selected_];
  width_ = Scale(196);
  detail_height_ = 0;
  HDC dc = GetDC(window_);
  if (!dc) return;
  const auto original = SelectObject(dc, title_font_);
  const auto fit = [&](const std::wstring& line) {
    SIZE size{};
    if (GetTextExtentPoint32W(dc, line.c_str(), static_cast<int>(line.size()), &size))
      width_ = std::clamp<int>(size.cx + 2 * Scale(kInset), width_, Scale(320));
  };
  fit(entry.text);
  SelectObject(dc, detail_font_);
  fit(preedit_);
  if (!entry.detail.empty()) {
    fit(entry.detail);
    RECT bounds{0, 0, width_ - 2 * Scale(kInset), 0};
    DrawTextW(dc, entry.detail.c_str(), -1, &bounds, kDetailFormat | DT_CALCRECT);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    const int line = metrics.tmHeight > 0 ? metrics.tmHeight : Scale(16);
    detail_height_ = std::min<int>(bounds.bottom, 3 * line) + Scale(6);
  }
  SelectObject(dc, original);
  ReleaseDC(window_, dc);
}

void CandidateMenu::Place() {
  MONITORINFO info{sizeof(info)};
  if (!GetMonitorInfoW(MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), &info)) {
    Close();
    return;
  }
  const auto& work = info.rcWork;
  width_ = std::min<int>(width_, work.right - work.left);
  const int width = width_;
  // On short work areas preserve all commands before allocating space to hints.
  const int required = ItemRect(ActionCount() - 1).bottom + Scale(kPadding) - detail_height_;
  if (!pins_ && required + detail_height_ > work.bottom - work.top) detail_height_ = 0;
  const int height = ItemRect(pins_ ? 9 : ActionCount() - 1).bottom + Scale(kPadding);
  const auto position = [this](int anchor, int extent, int low, int high) {
    const auto after = anchor + Scale(3);
    const auto before = anchor - Scale(3) - extent;
    return std::clamp(after + extent <= high ? after : before, low, std::max(low, high - extent));
  };
  // The shorter pin grid must not flip across the pointer at a screen edge.
  RECT current{};
  const bool keep_origin = pins_ && GetWindowRect(window_, &current);
  const int x = keep_origin ? current.left : position(anchor_.x, width, work.left, work.right);
  const int y = keep_origin ? current.top : position(anchor_.y, height, work.top, work.bottom);
  if (auto region = CreateRoundRectRgn(0, 0, width + 1, height + 1, Scale(12), Scale(12)))
    if (!SetWindowRgn(window_, region, FALSE)) DeleteObject(region);
  SetWindowPos(window_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(window_, nullptr, FALSE);
}

void CandidateMenu::ShowPins(bool show) {
  pins_ = show;
  hover_ = pressed_ = -1;
  Place();
}

RECT CandidateMenu::ItemRect(int index) const {
  const int pad = Scale(kPadding), row = Scale(kRow);
  const int line = pins_ && index ? 1 + (index - 1) / 3 : index;
  int y = pad + HeaderHeight() + line * row;
  if (!pins_) {
    if (entries_[selected_].corrected && index >= kCorrectionRows) y += Scale(7);
    if (index == ActionCount() - 1) y += Scale(7);
  }
  RECT item{pad, y, width_ - pad, y + row};
  if (pins_ && index) {
    const int column = (index - 1) % 3;
    const int inner = width_ - 2 * pad;
    item.left += MulDiv(inner, column, 3);
    item.right = pad + MulDiv(inner, column + 1, 3);
  }
  return item;
}

int CandidateMenu::Hit(int x, int y) const {
  for (int i = 0; i < (pins_ ? 10 : ActionCount()); ++i) {
    const auto rect = ItemRect(i);
    if (PtInRect(&rect, POINT{x, y})) return i;
  }
  return -1;
}

void CandidateMenu::Paint() {
  PAINTSTRUCT paint{};
  HDC window_dc = BeginPaint(window_, &paint);
  RECT rect{};
  GetClientRect(window_, &rect);
  HDC dc = CreateCompatibleDC(window_dc);
  auto buffer = CreateCompatibleBitmap(window_dc, rect.right, rect.bottom);
  if (!dc || !buffer) {
    if (dc) DeleteDC(dc);
    if (buffer) DeleteObject(buffer);
    EndPaint(window_, &paint);
    return;
  }
  const auto previous_bitmap = SelectObject(dc, buffer);
  const auto previous_font = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
  const auto previous_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
  const auto previous_pen = SelectObject(dc, GetStockObject(DC_PEN));
  const int inset = Scale(kInset);
  HIGHCONTRASTW contrast{sizeof(contrast)};
  const bool high = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                    (contrast.dwFlags & HCF_HIGHCONTRASTON);
  const COLORREF paper = high ? GetSysColor(COLOR_MENU) :
      dark_ ? RGB(34, 29, 26) : RGB(255, 252, 249);
  const COLORREF ink = high ? GetSysColor(COLOR_MENUTEXT) :
      dark_ ? RGB(242, 234, 228) : RGB(60, 60, 60);
  const COLORREF border = high ? ink : dark_ ? RGB(74, 60, 54) : RGB(226, 223, 221);
  const COLORREF muted = high ? ink : dark_ ? RGB(181, 164, 156) : RGB(115, 100, 96);
  const COLORREF accent = high ? ink : dark_ ? RGB(240, 154, 153) : RGB(147, 68, 77);
  const COLORREF hover = dark_ ? RGB(52, 41, 35) : RGB(249, 224, 222);
  const COLORREF press = dark_ ? RGB(66, 50, 44) : RGB(245, 209, 207);
  SetDCPenColor(dc, border);
  SetDCBrushColor(dc, paper);
  FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  RoundRect(dc, 0, 0, rect.right, rect.bottom, Scale(12), Scale(12));
  SetBkMode(dc, TRANSPARENT);
  const auto divider = [&](int y) {
    MoveToEx(dc, inset, y, nullptr);
    LineTo(dc, rect.right - inset, y);
  };
  const auto& entry = entries_[selected_];
  constexpr UINT single_line = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
  RECT title{inset, Scale(8), rect.right - inset, Scale(30)};
  SelectObject(dc, title_font_);
  SetTextColor(dc, ink);
  DrawTextW(dc, entry.text.c_str(), -1, &title, single_line);
  SelectObject(dc, detail_font_);
  SetTextColor(dc, muted);
  int y = title.bottom;
  if (!preedit_.empty()) {
    RECT spelling{inset, y, rect.right - inset, y + Scale(20)};
    DrawTextW(dc, preedit_.c_str(), -1, &spelling, single_line);
    y = spelling.bottom;
  }
  if (detail_height_) {
    RECT detail{inset, y + Scale(3), rect.right - inset, y + detail_height_};
    DrawTextW(dc, entry.detail.c_str(), -1, &detail, kDetailFormat | DT_END_ELLIPSIS | DT_EDITCONTROL);
  }
  divider(HeaderHeight());
  if (!pins_) {
    if (entry.corrected) divider(ItemRect(kCorrectionRows).top - Scale(4));
    divider(ItemRect(ActionCount() - 1).top - Scale(4));
  }

  SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
  SelectObject(dc, GetStockObject(NULL_PEN));
  const auto* actions = kActions + (kActionCount - ActionCount());
  for (int i = 0; i < (pins_ ? 10 : ActionCount()); ++i) {
    auto item = ItemRect(i);
    if (i == hover_) {
      SetDCBrushColor(dc, high ? GetSysColor(COLOR_HIGHLIGHT) : i == pressed_ ? press : hover);
      RoundRect(dc, item.left, item.top, item.right, item.bottom, Scale(8), Scale(8));
    }
    const auto color = high && i == hover_ ? GetSysColor(COLOR_HIGHLIGHTTEXT) :
        !pins_ && actions[i].command == 3 ? accent : ink;
    SetTextColor(dc, color);
    const auto text = pins_ ? (i ? std::to_wstring(i) : std::wstring(L"‹  返回")) :
                              std::wstring(actions[i].label);
    if (!pins_ || !i) item.left = inset;
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &item,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | (pins_ && i ? DT_CENTER : DT_LEFT));
    if (!pins_ && actions[i].command == 5) {
      item.right = rect.right - inset;
      DrawTextW(dc, L"›", 1, &item, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }
  }
  BitBlt(window_dc, 0, 0, rect.right, rect.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, previous_pen);
  SelectObject(dc, previous_brush);
  SelectObject(dc, previous_font);
  SelectObject(dc, previous_bitmap);
  DeleteObject(buffer);
  DeleteDC(dc);
  EndPaint(window_, &paint);
}

LRESULT CALLBACK CandidateMenu::WindowProc(HWND hwnd, UINT message, WPARAM word, LPARAM data) {
  if (message == WM_NCCREATE) {
    auto menu = static_cast<CandidateMenu*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
    menu->window_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(menu));
  }
  auto menu = reinterpret_cast<CandidateMenu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCDESTROY && menu) {
    if (std::exchange(menu->watching_clicks_, false)) SetClickTarget(hwnd, false);
    menu->window_ = nullptr;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    return DefWindowProcW(hwnd, message, word, data);
  }
  return menu ? menu->Handle(message, word, data) : DefWindowProcW(hwnd, message, word, data);
}

LRESULT CandidateMenu::Handle(UINT message, WPARAM word, LPARAM data) {
  switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR: {
      POINT point{};
      GetCursorPos(&point);
      ScreenToClient(window_, &point);
      SetCursor(LoadCursorW(nullptr, Hit(point.x, point.y) >= 0 ? IDC_HAND : IDC_ARROW));
      return TRUE;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: Paint(); return 0;
    case WM_MOUSEMOVE: {
      TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window_, 0};
      TrackMouseEvent(&tracking);
      const auto item = Hit(GET_X_LPARAM(data), GET_Y_LPARAM(data));
      if (item != hover_) {
        hover_ = item;
        InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    }
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
    case WM_MOUSELEAVE:
      hover_ = pressed_ = -1;
      InvalidateRect(window_, nullptr, FALSE);
      return 0;
    case WM_RBUTTONUP:
      if (pins_) ShowPins(false);
      else Close();
      return 0;
    case WM_LBUTTONDOWN:
      pressed_ = hover_ = Hit(GET_X_LPARAM(data), GET_Y_LPARAM(data));
      InvalidateRect(window_, nullptr, FALSE);
      return 0;
    case WM_LBUTTONUP: {
      CheckForeground();
      if (!window_) return 0;
      const int index = Hit(GET_X_LPARAM(data), GET_Y_LPARAM(data));
      if (std::exchange(pressed_, -1) != index || index < 0) {
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      const auto* actions = kActions + (kActionCount - ActionCount());
      const unsigned action = pins_ ? 10 + index : actions[index].command;
      if (action == 5 || (pins_ && index == 0)) {
        ShowPins(!pins_);
        return 0;
      }
      auto select = std::move(on_select_);
      Close();
      if (select) select(action);
      return 0;
    }
    case WM_INPUT: {
      const bool press = IsButtonPress(data);
      const auto result = DefWindowProcW(window_, message, word, data);
      if (press) {
        const auto location = GetMessagePos();
        const POINT point{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
        RECT bounds{};
        if (!GetWindowRect(window_, &bounds) || !PtInRect(&bounds, point)) Close();
      }
      return result;
    }
    case WM_ACTIVATEAPP:
      if (!word) Close();
      return 0;
    case WM_DISPLAYCHANGE:
      Close();
      return 0;
  }
  return DefWindowProcW(window_, message, word, data);
}

}  // namespace hanlin
