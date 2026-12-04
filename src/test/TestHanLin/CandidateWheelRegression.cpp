#include <windows.h>
#include <atlbase.h>
#include <atlwin.h>
#include <wtl/atlapp.h>
#include <WeaselUI.h>

#include <cstdio>
#include <vector>

CAppModule _Module;

int main() {
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
  _Module.Init(nullptr, GetModuleHandleW(nullptr));
  HWND owner = CreateWindowExW(0, L"STATIC", L"HanLin wheel regression",
                               WS_POPUP, 0, 0, 400, 200, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
  if (!owner) return 2;

  int failures = 0;
  auto check = [&](bool okay, const char* name) {
    std::printf("%s %s\n", okay ? "PASS" : "FAIL", name);
    if (!okay) ++failures;
  };

  {
    weasel::UI ui;
    ui.style().ssf_enabled = false;
    ui.style().inline_preedit = false;
    ui.style().layout_type = weasel::UIStyle::LAYOUT_HORIZONTAL;
    ui.style().font_face = ui.style().label_font_face =
        ui.style().comment_font_face = L"Microsoft YaHei UI";
    ui.style().font_point = ui.style().label_font_point =
        ui.style().comment_font_point = 12;
    if (!ui.Create(owner)) return 2;

    std::vector<bool> pages;
    ui.SetUICallBack([&](size_t*, size_t*, bool*, bool* scroll_next) {
      if (scroll_next) pages.push_back(*scroll_next);
    });
    auto compose = [&](const wchar_t* preedit) {
      weasel::Context context;
      weasel::Status status;
      status.composing = true;
      context.preedit.str = preedit;
      context.cinfo.candies.emplace_back(L"你好");
      context.cinfo.comments.emplace_back(L"");
      context.cinfo.labels.emplace_back(L"1");
      ui.Update(context, status);
      ui.UpdateInputPosition({350, 210, 351, 230});
    };
    auto wheel = [&](int delta) {
      SendMessageW(ui.panel_hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(0, delta), 0);
    };

    compose(L"ni");
    ui.Show();
    check(ui.IsShown(), "visible candidate panel");
    check(SendMessageW(ui.panel_hwnd(), WM_MOUSEACTIVATE, 0,
                       MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATE,
          "clicking candidates keeps focus in the typing application");
    RECT original = {}, repeated = {}, moved = {};
    check(GetWindowRect(ui.panel_hwnd(), &original), "candidate bounds available");
    ui.UpdateInputPosition({350, 210, 351, 230});
    check(GetWindowRect(ui.panel_hwnd(), &repeated) && EqualRect(&original, &repeated),
          "repeating the caret anchor keeps the candidate panel steady");
    ui.UpdateInputPosition({430, 210, 431, 230});
    check(GetWindowRect(ui.panel_hwnd(), &moved) && moved.left - original.left == 80 &&
              moved.top == original.top && moved.right - original.right == 80,
          "a new caret anchor moves the candidate panel without changing its size");
    ui.UpdateInputPosition({350, 210, 351, 230});
    wheel(30);
    wheel(30);
    wheel(30);
    check(pages.empty(), "partial scroll events do not skip pages");
    wheel(30);
    check(pages == std::vector<bool>{false}, "one full positive notch pages backward once");
    pages.clear();
    wheel(-120);
    check(pages == std::vector<bool>{true}, "standard negative notch pages forward");
    pages.clear();
    wheel(80);
    wheel(-40);
    wheel(80);
    check(pages == std::vector<bool>{false}, "reversing direction cancels partial motion");
    pages.clear();
    wheel(-80);
    ui.Hide();
    ui.Show();
    wheel(-40);
    check(pages.empty(), "hiding discards wheel motion from the old popup");
    wheel(-80);
    check(pages == std::vector<bool>{true}, "scrolling resumes after showing the popup");
    pages.clear();
    wheel(80);
    compose(L"nihao");
    wheel(40);
    check(pages.empty(), "new composition discards old partial scrolling");
    wheel(80);
    check(pages == std::vector<bool>{false}, "the new composition responds to fresh scrolling");
  }
  DestroyWindow(owner);
  _Module.Term();
  CoUninitialize();
  return failures ? 1 : 0;
}
