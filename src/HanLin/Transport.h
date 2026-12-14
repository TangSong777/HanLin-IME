#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace hanlin {

enum class Command : uint32_t {
  Open,
  Close,
  Key,
  Select,
  Highlight,
  Page,
  SetAscii,
  Place,
  Clear,
  Blur,
  Focus,
  OpenTrayMenu,
  Health,
  CandidatePreference,
};

constexpr uint32_t kProtocolVersion = 2;
constexpr uint32_t kMaxCandidates = 64;
// Place uses args[4]. Older hosts interpret any nonzero value as visible.
constexpr int32_t kVisiblePlacement = 1;
constexpr int32_t kCenterPlacement = 2;
constexpr int32_t kDetachedPlacement = 4;
// Key args[2] and SetAscii args[1] use bit 1 to carry a caret at args[3..4].
constexpr int32_t kModeTipAtCaret = 2;
constexpr UINT kCandidateAction = WM_APP + 24;
constexpr wchar_t kClientWindowClass[] = L"HanLinTipEvents";

struct Request {
  uint32_t version = kProtocolVersion;
  Command command = Command::Open;
  uint64_t session = 0;
  std::array<int32_t, 6> args{};
};

struct Candidate {
  std::wstring text;
  std::wstring comment;
  std::wstring label;
};

struct State {
  uint64_t session = 0;
  bool handled = false;
  bool ascii = false;
  bool composing = false;
  bool last_page = false;
  bool inline_preedit = false;
  bool has_caret = false;
  uint32_t caret = 0;
  uint32_t page = 0;
  uint32_t selection = 0;
  uint32_t menu_revision = 0;
  std::wstring preedit;
  std::wstring commit;
  std::vector<Candidate> candidates;
};

class Client {
 public:
  Client();
  bool Call(const Request& request, State& result, bool wake_host = false,
            bool* dispatched = nullptr, DWORD timeout_override = 0) const;
  void WakeIfMissing() const;

 private:
  std::wstring endpoint_;
};

// The dispatcher may return its current frame or use the supplied reply.
// RunTransport serializes it before processing any more window messages.
int RunTransport(const std::function<State&(const Request&, DWORD, State&)>& dispatch);
std::wstring UserSid();

}  // namespace hanlin
