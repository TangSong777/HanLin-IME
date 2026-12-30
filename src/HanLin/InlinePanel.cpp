#include "InlinePanel.h"
#include "TsfObjects.h"
#include <windowsx.h>
#include <algorithm>
#include <utility>

namespace hanlin {
namespace {
constexpr wchar_t kPanel[] = L"HanLinInlineCandidates";
}

void InlinePanel::Update(const State& state) {
  if (revision_ != state.menu_revision || session_ != state.session) {
    menu_.Update(state);
    hover_ = -1;
  }
  revision_ = state.menu_revision;
  session_ = state.session;
  count_ = state.candidates.size();
}

void InlinePanel::Hide() {
  menu_.Close();
  if (window_) DestroyWindow(window_);
  UnregisterClassW(kPanel, module_instance);
  count_ = 0;
  revision_ = 0;
  frame_ = {};
  if (dc_) DeleteDC(std::exchange(dc_, nullptr));
  if (bitmap_) DeleteObject(std::exchange(bitmap_, nullptr));
  pixels_ = {};
  size_ = {};
  bits_ = nullptr;
  hover_ = -1;
}

bool InlinePanel::Show(HWND notify, RECT caret) {
  if (!notify || !count_) return false;
  caret_ = caret;
  notify_ = notify;
  const HWND owner = GetForegroundWindow();
  if (!window_) {
    WNDCLASSW cls{};
    cls.hInstance = module_instance;
    cls.lpszClassName = kPanel;
    cls.lpfnWndProc = Proc;
    cls.hCursor = LoadCursorW(nullptr, IDC_HAND);
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    if (!CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED, kPanel,
        kName, WS_POPUP, 0, 0, 0, 0, owner, nullptr, module_instance, this)) return false;
  }
  if (!Render()) return false;
  ShowWindow(window_, SW_SHOWNOACTIVATE);
  return true;
}

bool InlinePanel::Render() {
  MONITORINFO info{sizeof(info)};
  if (!GetMonitorInfoW(MonitorFromRect(&caret_, MONITOR_DEFAULTTONEAREST), &info)) return false;
  Request request{kProtocolVersion, Command::RenderPanel, session_,
                  {hover_, static_cast<int32_t>(revision_), caret_.left, caret_.top}};
  auto& reply = pixels_;
  if (!client_.Call(request, reply) || reply.panel_bytes < sizeof(PanelHeader)) return false;
  PanelHeader header;
  memcpy(&header, reply.panel.data(), sizeof(header));
  const RECT work = info.rcWork;
  const int w = header.width, h = header.height;
  if (header.session != session_ || header.revision != revision_ ||
      !header.count || header.count > count_ || header.count > kMaxCandidates ||
      w <= 0 || h <= 0 || w > work.right - work.left || h > work.bottom - work.top ||
      static_cast<uint64_t>(w) * h * 4 != reply.panel_bytes - sizeof(header)) return false;

  BITMAPINFO bitmap{};
  bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bitmap.bmiHeader.biWidth = w;
  bitmap.bmiHeader.biHeight = -h;
  bitmap.bmiHeader.biPlanes = 1;
  bitmap.bmiHeader.biBitCount = 32;
  if (!dc_) dc_ = CreateCompatibleDC(nullptr);
  if (!dc_) return false;
  if (size_.cx != w || size_.cy != h) {
    void* bits = nullptr;
    auto surface = CreateDIBSection(dc_, &bitmap, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!surface) return false;
    if (bitmap_) DeleteObject(bitmap_);
    bitmap_ = surface;
    bits_ = bits;
    size_ = {w, h};
  }
  memcpy(bits_, reply.panel.data() + sizeof(header), reply.panel_bytes - sizeof(header));
  auto old = SelectObject(dc_, bitmap_);
  const int gap = MulDiv(6, GetDpiForWindow(window_), 96);
  POINT position{std::clamp<LONG>(caret_.left, work.left, work.right - w),
                 caret_.bottom + gap};
  if (position.y + h > work.bottom) position.y = caret_.top - h - gap;
  position.y = std::clamp<LONG>(position.y, work.top, work.bottom - h);
  POINT origin{};
  SIZE size{w, h};
  BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  const BOOL ok = UpdateLayeredWindow(window_, nullptr, &position, &size, dc_,
                                      &origin, 0, &blend, ULW_ALPHA);
  SelectObject(dc_, old);
  if (ok) frame_ = header;
  return ok != FALSE;
}

void InlinePanel::Post(Command command, int value) {
  PostMessageW(notify_, kCandidateAction, revision_, MAKELPARAM(static_cast<WORD>(command), value));
}

LRESULT CALLBACK InlinePanel::Proc(HWND window, UINT msg, WPARAM word, LPARAM data) {
  auto self = reinterpret_cast<InlinePanel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    self = static_cast<InlinePanel*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
    self->window_ = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (!self) return DefWindowProcW(window, msg, word, data);
  switch (msg) {
    case WM_NCDESTROY: self->window_ = nullptr; break;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_CANCELMODE:
      self->menu_.Close();
      return 0;
    case WM_MOUSEWHEEL: self->Post(Command::Page, GET_WHEEL_DELTA_WPARAM(word) > 0); return 0;
    case WM_MOUSELEAVE:
      self->hover_ = -1;
      self->Render();
      return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
      POINT point{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
      int hit = -1;
      const auto& frame = self->frame_;
      if (msg == WM_LBUTTONUP && (PtInRect(&frame.previous, point) || PtInRect(&frame.next, point))) {
        self->Post(Command::Page, PtInRect(&frame.previous, point));
        return 0;
      }
      for (int i = 0; i < static_cast<int>(frame.count); ++i)
        if (PtInRect(&frame.cells[i], point)) hit = i;
      if (msg == WM_MOUSEMOVE && self->hover_ != hit) {
        self->hover_ = hit;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window};
        TrackMouseEvent(&track);
        self->Render();
      } else if (hit >= 0 && msg == WM_LBUTTONUP) {
        self->Post(Command::Select, hit);
      } else if (hit >= 0 && msg == WM_RBUTTONUP) {
        ClientToScreen(window, &point);
        const auto revision = self->revision_;
        if (frame.revision != revision || frame.session != self->session_) return 0;
        self->menu_.Show(window, point, hit, [self, hit, revision](unsigned action) {
          if (self->revision_ == revision)
            self->Post(Command::CandidatePreference, hit | (action << 8));
        });
      }
      return 0;
    }
  }
  return DefWindowProcW(window, msg, word, data);
}
}  // namespace hanlin
