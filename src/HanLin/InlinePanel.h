#pragma once
#include "CandidateMenu.h"
#include "Transport.h"

namespace hanlin {
class InlinePanel {
 public:
  ~InlinePanel() { Hide(); }
  void Update(const State& state);
  bool Show(HWND notify, RECT caret);
  void Hide();

 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  bool Render();
  void Post(Command command, int value);
  HWND window_ = nullptr;
  HWND notify_ = nullptr;
  Client client_;
  State pixels_;
  HDC dc_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  void* bits_ = nullptr;
  SIZE size_{};
  RECT caret_{};
  uint64_t session_ = 0;
  size_t count_ = 0;
  PanelHeader frame_{};
  CandidateMenu menu_;
  uint32_t revision_ = 0;
  int hover_ = -1;
};
}  // namespace hanlin
