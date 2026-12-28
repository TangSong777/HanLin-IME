#include "TransportWire.h"

#include <memory>
#include <type_traits>

namespace hanlin {
namespace {
using namespace wire;
using Dispatcher = std::function<State&(const Request&, DWORD, State&)>;

constexpr DWORD kReceiveTimeout = 500;
constexpr DWORD kMinListeners = 2;
constexpr DWORD kIdleLimit = 3;
// Leave one wait slot for window messages. Each protocol has its own quota.
constexpr DWORD kCapacity = (MAXIMUM_WAIT_OBJECTS - 1) / 2;

template <typename T>
void Append(std::vector<uint8_t>& packet, const T& value) {
  static_assert(std::is_trivially_copyable_v<T>);
  const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
  packet.insert(packet.end(), bytes, bytes + sizeof(value));
}

bool AppendString(std::vector<uint8_t>& packet, const std::wstring& value,
                  bool compact) {
  const auto size = compact ? sizeof(uint16_t) : sizeof(uint32_t);
  if (packet.size() + size > kMaxPacket ||
      value.size() > (kMaxPacket - packet.size() - size) / sizeof(wchar_t))
    return false;
  if (compact) Append(packet, static_cast<uint16_t>(value.size()));
  else Append(packet, static_cast<uint32_t>(value.size()));
  const auto* bytes = reinterpret_cast<const uint8_t*>(value.data());
  packet.insert(packet.end(), bytes, bytes + value.size() * sizeof(wchar_t));
  return true;
}

bool WriteState(const State& state, std::vector<uint8_t>& packet, bool compact, uint32_t version, bool offer,
                uint64_t request_id) {
  uint32_t flags = offer ? PlacementAvailable : 0;
  if (request_id) flags |= SnapshotAvailable;
  if (state.handled) flags |= Handled;
  if (state.ascii) flags |= Ascii;
  if (state.composing) flags |= Composing;
  if (state.last_page) flags |= LastPage;
  if (state.inline_preedit) flags |= InlinePreedit;
  if (state.has_caret) flags |= HasCaret;
  packet.clear();
  Append(packet, ResponseHeader{version, flags, state.session, state.caret,
                                state.page, state.selection,
                                static_cast<uint32_t>(state.candidates.size()),
                                state.menu_revision, compact ? kCompactLengths : 0u});
  if (!AppendString(packet, state.preedit, compact) ||
      !AppendString(packet, state.commit, compact))
    return false;
  for (const auto& candidate : state.candidates)
    if (!AppendString(packet, candidate.text, compact) ||
        !AppendString(packet, candidate.comment, compact) ||
        !AppendString(packet, candidate.label, compact))
      return false;
  if (request_id) {
    Append(packet, request_id);
    Append(packet, state.correction_mask);
    if (!AppendString(packet, state.snapshot, compact)) return false;
  }
  return true;
}

enum class Phase { Connect, Read, Reply, Drain };
struct Slot {
  uint32_t version = 0;
  HANDLE pipe = INVALID_HANDLE_VALUE;
  OVERLAPPED io{};
  Phase phase{};
  bool pending = false;
  bool already_connected = false;
  bool offer = false;
  ULONGLONG deadline = 0;
  Request request{};
  std::vector<uint8_t> reply;
  uint8_t extra{};
  ~Slot() {
    if (pipe != INVALID_HANDLE_VALUE) {
      if (pending) CancelIo(pipe, io);
      CloseHandle(pipe);
    }
    if (io.hEvent) CloseHandle(io.hEvent);
  }
};

bool Begin(Slot& slot, Phase phase) {
  HANDLE event = slot.io.hEvent;
  slot.io = {};
  slot.io.hEvent = event;
  ResetEvent(event);
  slot.phase = phase;
  slot.already_connected = false;
  slot.deadline = phase == Phase::Connect ? 0 : GetTickCount64() + kReceiveTimeout;
  DWORD bytes = 0;
  BOOL done;
  if (phase == Phase::Connect) {
    done = ConnectNamedPipe(slot.pipe, &slot.io);
    if (!done && GetLastError() == ERROR_PIPE_CONNECTED) {
      slot.already_connected = true;
      return SetEvent(event) != FALSE;
    }
  } else if (phase == Phase::Read) {
    slot.request = {};
    done = ReadFile(slot.pipe, &slot.request, sizeof(Request), &bytes, &slot.io);
  } else if (phase == Phase::Reply) {
    done = WriteFile(slot.pipe, slot.reply.data(), static_cast<DWORD>(slot.reply.size()), &bytes, &slot.io);
  } else {
    // DisconnectNamedPipe discards unread replies. Wait for EOF independently.
    done = ReadFile(slot.pipe, &slot.extra, 1, &bytes, &slot.io);
  }
  slot.pending = !done && GetLastError() == ERROR_IO_PENDING;
  return slot.pending || (done && SetEvent(event));
}

bool Reply(Slot& slot, DWORD size, const Dispatcher& dispatch) {
  const auto& request = slot.request;
  static_assert(offsetof(Request, request_id) == 40);
  const bool correct = slot.version == 2 ? size == offsetof(Request, request_id) && request.version == 2
                                          : size == sizeof(request) && request.version == kProtocolVersion;
  ULONG process = 0;
  if (correct && GetNamedPipeClientProcessId(slot.pipe, &process)) {
    State response;
    auto& state = dispatch(request, process, response);
    auto& reply = slot.reply;
    if (request.command == Command::RenderPanel) reply.swap(state.panel);
    const int flags = request.args[5];
    const bool snapshot = request.version == kProtocolVersion &&
        (flags == (kCompactLengths | kOfferSnapshot) ||
         flags == (kCompactLengths | kOfferSnapshot | kOfferPlacement));
    const bool compact = snapshot || flags == kCompactLengths ||
        flags == (kCompactLengths | kOfferPlacement);
    slot.offer = request.version == kProtocolVersion && request.command == Command::Key &&
        compact && (flags & kOfferPlacement) && state.composing && !state.has_caret;
    const bool encoded = request.command == Command::RenderPanel
        ? !reply.empty() && reply.size() <= kPanelLimit
        : WriteState(state, reply, compact, request.version, slot.offer,
                     snapshot ? request.request_id : 0);
    state.commit.clear();
    return encoded && Begin(slot, Phase::Reply);
  }
  return false;
}

// OVERLAPPED addresses must stay stable while the wait set grows and shrinks.
class EndpointPool {
 public:
  EndpointPool(const std::wstring& sid, uint32_t version, SECURITY_ATTRIBUTES& attributes)
      : name_(Endpoint(sid, version)), version_(version), attributes_(attributes) {}

  bool Listen() {
    if (name_.empty()) return false;
    for (auto& slot : slots_) {
      if (listening_ >= kMinListeners) break;
      if (slot) continue;
      auto fresh = std::make_unique<Slot>();
      fresh->version = version_;
      fresh->io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if (!fresh->io.hEvent) break;
      fresh->pipe = CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
          (size_ ? 0 : FILE_FLAG_FIRST_PIPE_INSTANCE),
          PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
          kCapacity, static_cast<DWORD>(kMaxPacket), sizeof(Request), 0, &attributes_);
      if (fresh->pipe == INVALID_HANDLE_VALUE || !Begin(*fresh, Phase::Connect)) break;
      slot = std::move(fresh);
      ++listening_;
      ++size_;
    }
    return size_ != 0;
  }

  void Recycle(std::unique_ptr<Slot>& entry) {
    auto& slot = *entry;
    // Keep one spare above the refill threshold to reuse pipes on sequential keys.
    if (listening_ < kIdleLimit) {
      DisconnectNamedPipe(slot.pipe);
      if (slot.reply.capacity() > kMaxPacket) std::vector<uint8_t>().swap(slot.reply);
      if (Begin(slot, Phase::Connect)) {
        ++listening_;
        return;
      }
    }
    entry.reset();
    --size_;
  }

  void Complete(std::unique_ptr<Slot>& entry, const Dispatcher& dispatch) {
    auto& slot = *entry;
    DWORD size = 0;
    const bool ok = slot.already_connected || GetOverlappedResult(slot.pipe, &slot.io, &size, FALSE);
    slot.pending = false;
    if (slot.phase == Phase::Connect) --listening_;
    if (ok) {
      switch (slot.phase) {
        case Phase::Connect:
          if (Begin(slot, Phase::Read)) return;
          break;
        case Phase::Read:
          if (size && Reply(slot, size, dispatch)) return;
          break;
        case Phase::Reply:
          if (Begin(slot, slot.offer ? Phase::Read : Phase::Drain)) return;
          break;
        case Phase::Drain:
          break;
      }
    }
    Recycle(entry);
  }

  std::unique_ptr<Slot>& operator[](DWORD index) { return slots_[index]; }

 private:
  std::wstring name_;
  uint32_t version_;
  SECURITY_ATTRIBUTES& attributes_;
  std::array<std::unique_ptr<Slot>, kCapacity> slots_;
  DWORD size_ = 0;
  DWORD listening_ = 0;
};

}  // namespace

int RunTransport(const Dispatcher& dispatch) {
  const auto sid = UserSid();
  if (sid.empty()) return 1;
  // A TSF instance inside an app container opens the user's local endpoint.
  const auto descriptor = L"D:P(A;;GA;;;SY)(A;;GA;;;" + sid +
      L")(A;;0x12018b;;;AC)(A;;0x12018b;;;S-1-15-2-2)S:(ML;;NW;;;LW)";
  PSECURITY_DESCRIPTOR security = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor.c_str(), SDDL_REVISION_1,
                                                            &security, nullptr)) return 1;
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), security, FALSE};
  std::unique_ptr<void, decltype(&LocalFree)> descriptor_guard(security, LocalFree);
  EndpointPool current(sid, kProtocolVersion, attributes), legacy(sid, 2, attributes);
  if (!current.Listen() || !legacy.Listen()) return 1;
  struct ReadySignal {
    HANDLE event;
    ~ReadySignal() {
      if (event) {
        ResetEvent(event);
        CloseHandle(event);
      }
    }
  } ready{TransportReady(sid, true)};
  if (ready.event) SetEvent(ready.event);
  constexpr DWORD capacity = kCapacity * 2;
  auto pool = [&](DWORD index) -> EndpointPool& { return index % 2 ? legacy : current; };
  DWORD first = 0, completions = 0;
  for (;;) {
    // Replenish listeners before waiting, independently of slow readers or writers.
    if (!current.Listen() || !legacy.Listen()) return 1;
    HANDLE events[capacity];
    DWORD indices[capacity];
    DWORD count = 0, timeout = INFINITE;
    const auto now = GetTickCount64();
    for (DWORD n = 0; n < capacity; ++n) {
      const auto index = (first + n) % capacity;
      auto& entry = pool(index)[index / 2];
      if (!entry) continue;
      auto& slot = *entry;
      if (slot.deadline && slot.deadline <= now &&
          WaitForSingleObject(slot.io.hEvent, 0) == WAIT_TIMEOUT) {
        // If completion won the cancellation race, consume the completed
        // request normally. Never reuse OVERLAPPED before it has settled.
        CancelIoEx(slot.pipe, &slot.io);
        DWORD transferred = 0;
        if (!GetOverlappedResult(slot.pipe, &slot.io, &transferred, TRUE)) {
          slot.pending = false;
          pool(index).Recycle(entry);
          if (!entry) continue;
        }
      } else if (slot.deadline > now) {
        timeout = (std::min)(timeout, static_cast<DWORD>(slot.deadline - now));
      }
      events[count] = entry->io.hEvent;
      indices[count++] = index;
    }
    if (!count) return 1;
    const auto wait = MsgWaitForMultipleObjectsEx(count, events, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (wait == WAIT_TIMEOUT) continue;
    if (wait > WAIT_OBJECT_0 + count) return 1;
    const bool messages = wait == WAIT_OBJECT_0 + count;
    if (messages || ++completions >= 8) {
      completions = 0;
      MSG msg{};
      if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return 0;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
      if (messages) continue;
    }
    const DWORD index = indices[wait - WAIT_OBJECT_0];
    first = (index + 1) % capacity;
    auto& source = pool(index);
    source.Complete(source[index / 2], dispatch);
  }
}

}  // namespace hanlin
