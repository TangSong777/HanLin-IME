#pragma once

#include <windows.h>

#include <array>
#include <atomic>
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
  RenderPanel,
  RestoreSpelling,  // five 32-bit words, zero-padded ASCII, args[5] reserved
  MoveModeTip,
  RestoreChunk,  // args[0..3] ASCII, args[4] offset/size/end, args[5] flags
};

constexpr uint32_t kProtocolVersion = 3;
constexpr uint32_t kMaxCandidates = 64;
constexpr size_t kLegacySpellingBytes = 20;
constexpr size_t kSnapshotBytes = 384;
constexpr size_t kChunkBytes = 16;
constexpr int32_t kLastChunk = 1 << 24;
// Place uses args[4]. Older hosts interpret any nonzero value as visible.
constexpr int32_t kVisiblePlacement = 1;
constexpr int32_t kCenterPlacement = 2;
constexpr int32_t kDetachedPlacement = 4;
constexpr int32_t kInlinePlacement = 8;
// Key args[2] and SetAscii args[1] use bit 1 to carry a caret at args[3..4].
constexpr int32_t kModeTipAtCaret = 2;
constexpr DWORD kModeTipDuration = 3000;
constexpr UINT kCandidateAction = WM_APP + 24;
constexpr wchar_t kClientWindowClass[] = L"HanLinTipEvents";

struct Request {
  uint32_t version = kProtocolVersion;
  Command command = Command::Open;
  uint64_t session = 0;
  std::array<int32_t, 6> args{};
  // Retries reuse this id. The host can return the first result without
  // applying a mutating command twice when a reply was lost.
  uint64_t request_id = 0;
};

struct Candidate {
  std::wstring text;
  std::wstring comment;
  std::wstring label;
};

// Only RenderPanel uses this larger reply. The header is identical on x86/x64.
constexpr size_t kPanelLimit = 4 * 1024 * 1024;
struct PanelHeader {
  uint64_t session;
  uint32_t revision, count;
  int32_t width, height;
  RECT previous, next;
  RECT cells[kMaxCandidates];
};

struct State {
  std::vector<uint8_t> panel;
  DWORD panel_bytes = 0;  // Valid receive length in the reusable pixel buffer.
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
  // A negotiated reply binds the raw composition and any commit to a
  // particular session/request. A legacy peer omits this trailer.
  uint64_t input_revision = 0;
  uint64_t correction_mask = 0;
  std::wstring snapshot;
  std::wstring preedit;
  std::wstring commit;
  std::vector<Candidate> candidates;
};

class Client {
 public:
  Client();
  ~Client();
  bool Call(const Request& request, State& result, bool wake_host = false,
            bool* dispatched = nullptr, DWORD timeout_override = 0) const;
  void WakeIfMissing() const;
  // Caller owns the returned synchronization handle.
  HANDLE ReadyEvent() const;

 private:
  std::wstring endpoint_;
  mutable std::atomic<HANDLE> placement_pipe_{nullptr};
  mutable std::atomic<uint64_t> next_request_id_{1};
};

// The dispatcher may return its current frame or use the supplied reply.
// RunTransport serializes it before processing any more window messages.
int RunTransport(const std::function<State&(const Request&, DWORD, State&)>& dispatch);
std::wstring UserSid();

}  // namespace hanlin
