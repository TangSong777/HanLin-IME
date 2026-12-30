#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace hanlin {

struct State;

// The composing application retains focus while this tool window is open.
class CandidateMenu {
 public:
  ~CandidateMenu();
  static bool IsDetail(const State& state, size_t index);
  void Update(const State& state);
  void Show(HWND panel, POINT anchor, size_t index, std::function<void(unsigned)> on_select);
  void Close();
  void CheckForeground();
  void WatchOutsideClicks();

 private:
  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT message, WPARAM word, LPARAM data);
  void Paint();
  void Place();
  void ShowPins(bool show);
  void MeasureHeader();
  RECT ItemRect(int index) const;
  int Hit(int x, int y) const;
  int HeaderHeight() const;
  int ActionCount() const;
  int Scale(int logical) const { return MulDiv(logical, dpi_, 96); }

  HWND window_ = nullptr;
  HWND foreground_ = nullptr;
  HFONT font_ = nullptr;
  HFONT title_font_ = nullptr;
  HFONT detail_font_ = nullptr;
  struct Entry {
    bool corrected;
    std::wstring text;
    std::wstring detail;
  };
  std::vector<Entry> entries_;
  size_t selected_ = 0;
  std::wstring preedit_;
  int width_ = 0;
  int detail_height_ = 0;
  POINT anchor_{};
  UINT dpi_ = 96;
  int hover_ = -1;
  int pressed_ = -1;
  bool pins_ = false;
  bool dark_ = false;
  bool watching_clicks_ = false;
  std::function<void(unsigned)> on_select_;
};

}  // namespace hanlin
