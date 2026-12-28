#include "TransportWire.h"

#include <sddl.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <filesystem>
#include <type_traits>
#include <utility>

namespace hanlin {
using namespace wire;
namespace {

// Failure bounds only. Startup and I/O complete on kernel events.
constexpr DWORD kKeyTimeout = 400;
constexpr DWORD kOpenTimeout = 1500;

constexpr DWORD kClientAccess = FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES;

class Handle {
 public:
  explicit Handle(HANDLE handle) : value_(handle) {}
  ~Handle() { if (get()) CloseHandle(value_); }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  HANDLE release() { return std::exchange(value_, nullptr); }
  HANDLE get() const { return value_ == INVALID_HANDLE_VALUE ? nullptr : value_; }

 private:
  HANDLE value_;
};

void StartInstalledHost() {
  Handle maintenance(OpenEventW(SYNCHRONIZE, FALSE, L"Local\\HanLinMaintenance"));
  if (maintenance.get() || GetLastError() == ERROR_ACCESS_DENIED) return;
  Handle running(OpenMutexW(SYNCHRONIZE, FALSE, (L"Local\\HanLinEngineHost." + UserSid()).c_str()));
  if (running.get() || GetLastError() == ERROR_ACCESS_DENIED) return;

  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return;
  Handle token_handle(token);
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  if (!GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) ||
      elevation.TokenIsElevated) return;

  constexpr DWORD flags = RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY;
  constexpr wchar_t key[] = L"SOFTWARE\\HanLin";
  constexpr wchar_t name[] = L"InstallRoot";
  if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, flags, nullptr, nullptr, &size) != ERROR_SUCCESS) return;
  std::wstring root(size / sizeof(wchar_t), L'\0');
  if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, flags, nullptr, root.data(), &size) != ERROR_SUCCESS) return;
  const auto terminator = root.find(L'\0');
  if (terminator != std::wstring::npos) root.resize(terminator);
  const std::filesystem::path directory(root);
  if (!directory.is_absolute()) return;
  const auto launch = [](const std::filesystem::path& folder) {
    const auto executable = folder / L"HanLinHost.exe";
    std::wstring arguments = L"\"" + executable.wstring() + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), arguments.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &process)) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
  };

  // Match the login launcher only for the configured desktop deployment.
  // Elevated and UIAccess callers must never launch a user-writable program.
  DWORD ui_access = 0;
  wchar_t desktop[MAX_PATH]{}, profile[MAX_PATH]{};
  DWORD desktop_size = sizeof(desktop), profile_size = sizeof(profile);
  if (GetTokenInformation(token, TokenUIAccess, &ui_access, sizeof(ui_access), &size) && !ui_access &&
      !RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",
                    L"Desktop", RRF_RT_REG_SZ, nullptr, desktop, &desktop_size) &&
      !RegGetValueW(HKEY_CURRENT_USER, key, L"UserDataDir", RRF_RT_REG_SZ, nullptr, profile, &profile_size)) {
    const auto preferred = std::filesystem::path(desktop) / L"HanLin-IME";
    if (preferred.is_absolute() && preferred.root_name().wstring().size() == 2 &&
        preferred / L"Data" == profile &&
        GetFileAttributesW((preferred / L"RuntimeData\\default.yaml").c_str()) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW((preferred / L"rime.dll").c_str()) != INVALID_FILE_ATTRIBUTES &&
        launch(preferred)) return;
  }
  launch(directory);
}

class PacketReader {
 public:
  PacketReader(const uint8_t* packet, size_t size) : packet_(packet), size_(size) {}

  template <typename T>
  bool Read(T& result) {
    if (size_ < sizeof(T)) return false;
    std::memcpy(&result, packet_, sizeof(T));
    Advance(sizeof(T));
    return true;
  }

  bool Read(std::wstring& value, bool compact) {
    uint32_t length = 0;
    if (compact) {
      uint16_t short_length = 0;
      if (!Read(short_length)) return false;
      length = short_length;
    } else if (!Read(length)) {
      return false;
    }
    if (length > size_ / sizeof(wchar_t)) return false;
    value.resize(length);
    auto count = length * sizeof(wchar_t);
    std::memcpy(value.data(), packet_, count);
    Advance(count);
    return true;
  }

  bool Done() const { return size_ == 0; }

 private:
  void Advance(size_t count) { packet_ += count; size_ -= count; }
  const uint8_t* packet_;
  size_t size_;
};

bool ReadState(const uint8_t* packet, size_t size, State& result, ResponseHeader& header) {
  PacketReader reader(packet, size);
  State state;
  if (!reader.Read(header) || header.version != kProtocolVersion ||
      header.candidate_count > kMaxCandidates || header.encoding > kCompactLengths)
    return false;
  const bool compact = header.encoding == kCompactLengths;
  if (!reader.Read(state.preedit, compact) || !reader.Read(state.commit, compact))
    return false;
  state.session = header.session;
  state.handled = (header.flags & Handled) != 0;
  state.ascii = (header.flags & Ascii) != 0;
  state.composing = (header.flags & Composing) != 0;
  state.last_page = (header.flags & LastPage) != 0;
  state.inline_preedit = (header.flags & InlinePreedit) != 0;
  state.has_caret = (header.flags & HasCaret) != 0;
  state.caret = (std::min)(header.caret, static_cast<uint32_t>(state.preedit.size()));
  state.page = header.page;
  state.selection = header.selection;
  state.menu_revision = header.menu_revision;
  state.candidates.resize(header.candidate_count);
  for (auto& candidate : state.candidates)
    if (!reader.Read(candidate.text, compact) ||
        !reader.Read(candidate.comment, compact) ||
        !reader.Read(candidate.label, compact))
      return false;
  if (header.flags & SnapshotAvailable) {
    if (!reader.Read(state.input_revision) || !reader.Read(state.correction_mask) ||
        !reader.Read(state.snapshot, compact) || state.snapshot.size() > kSnapshotBytes)
      return false;
  }
  if (!reader.Done()) return false;
  result = std::move(state);
  return true;
}

}  // namespace

std::wstring UserSid() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
  Handle token_guard(token);
  DWORD bytes = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
  if (!bytes) return {};
  std::vector<uint8_t> buffer(bytes);
  if (!GetTokenInformation(token, TokenUser, buffer.data(), bytes, &bytes)) return {};
  const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
  PWSTR sid = nullptr;
  if (!ConvertSidToStringSidW(user->User.Sid, &sid)) return {};
  std::wstring result(sid);
  LocalFree(sid);
  return result;
}

Client::Client() : endpoint_(Endpoint(UserSid())) {}

Client::~Client() {
  if (auto pipe = placement_pipe_.load()) CloseHandle(pipe);
}

HANDLE Client::ReadyEvent() const { return TransportReady(UserSid(), false); }

void Client::WakeIfMissing() const {
  if (!endpoint_.empty() && !WaitNamedPipeW(endpoint_.c_str(), 1) &&
      GetLastError() == ERROR_FILE_NOT_FOUND) StartInstalledHost();
}

bool Client::Call(const Request& request, State& result, bool wake_host, bool* dispatched,
                  DWORD timeout_override) const {
  if (dispatched) *dispatched = false;
  if (endpoint_.empty()) return false;
  // A live TIP may retain its token while maintenance restarts the host.
  // Reconnect before dispatch, so no uncertain mutation is replayed here.
  const bool reconnect = wake_host && (request.command == Command::Open ||
      request.command == Command::Key || request.command == Command::SetAscii);
  const bool menu = request.command == Command::OpenTrayMenu && wake_host;
  auto outbound = request;
  if (!outbound.request_id)
    outbound.request_id = next_request_id_.fetch_add(1, std::memory_order_relaxed);
  const auto deadline = GetTickCount64() +
      (timeout_override ? timeout_override : wake_host && request.command == Command::Open ? kOpenTimeout : menu ? 305 : kKeyTimeout);
  const auto remaining = [deadline]() -> DWORD {
    const auto now = GetTickCount64();
    return now < deadline ? static_cast<DWORD>(deadline - now) : 0;
  };
  const auto connect = [&] {
    return CreateFileW(endpoint_.c_str(), kClientAccess, 0, nullptr, OPEN_EXISTING,
                       FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
  };
  HANDLE pipe = placement_pipe_.exchange(nullptr);
  if (pipe && request.command != Command::Place) {
    CloseHandle(pipe);
    pipe = nullptr;
  }
  const bool reused = pipe != nullptr;
  if (!pipe) pipe = connect();
  bool started = false;
  while (pipe == INVALID_HANDLE_VALUE) {
    const auto error = GetLastError();
    const auto budget = remaining();
    if (!budget) return false;
    if (error == ERROR_FILE_NOT_FOUND && (reconnect || menu)) {
      if (started) return false;
      started = true;
      Handle ready(ReadyEvent());
      WakeIfMissing();
      // Recheck after subscribing: the server could already have opened the pipe.
      pipe = connect();
      if (pipe != INVALID_HANDLE_VALUE) break;
      if (GetLastError() == ERROR_PIPE_BUSY) continue;
      if (!ready.get() || WaitForSingleObject(ready.get(), remaining()) != WAIT_OBJECT_0) return false;
    } else if (error == ERROR_PIPE_BUSY) {
      if (!WaitNamedPipeW(endpoint_.c_str(), budget)) {
        // The pipe can vanish between CreateFile and WaitNamedPipe during restart.
        if (!reconnect || GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        continue;
      }
    } else {
      return false;
    }
    pipe = connect();
  }
  Handle pipe_guard(pipe);
  if (!pipe_guard.get()) return false;
  if (request.command == Command::OpenTrayMenu) {
    ULONG server = 0;
    if (GetNamedPipeServerProcessId(pipe, &server)) AllowSetForegroundWindow(server);
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (!reused && !SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr)) return false;
  Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  if (!event.get()) return false;
  OVERLAPPED operation{};
  operation.hEvent = event.get();
  outbound.args[5] = kCompactLengths;
  switch (request.command) {
    case Command::Key:
    case Command::Select:
    case Command::Highlight:
    case Command::Page:
    case Command::SetAscii:
    case Command::CandidatePreference:
    case Command::RestoreChunk:
      outbound.args[5] |= kOfferSnapshot;
      break;
    default: break;
  }
  std::array<uint8_t, kMaxPacket> normal;
  const bool render = request.command == Command::RenderPanel;
  if (request.command == Command::Key) outbound.args[5] |= kOfferPlacement;
  if (render && result.panel.size() != kPanelLimit) {
    try {
      result.panel.resize(kPanelLimit);
    } catch (const std::bad_alloc&) {
      return false;
    }
  }
  auto response = render ? result.panel.data() : normal.data();
  DWORD size = 0;
  if (dispatched) *dispatched = true;
  if (!TransactNamedPipe(pipe, &outbound, sizeof(outbound), response,
                         static_cast<DWORD>(render ? kPanelLimit : normal.size()), &size, &operation)) {
    if (GetLastError() != ERROR_IO_PENDING) {
      // Only idempotent placement ever uses a cached handle.
      const DWORD budget = remaining();
      if (reused && budget) return Call(outbound, result, false, dispatched, budget);
      return false;
    }
    if (WaitForSingleObject(event.get(), remaining()) != WAIT_OBJECT_0) {
      CancelIo(pipe, operation);
      return false;
    }
    if (!GetOverlappedResult(pipe, &operation, &size, FALSE)) return false;
  }
  if (render) {
    if (size < sizeof(PanelHeader)) return false;
    result.panel_bytes = size;
    return true;
  }
  ResponseHeader header{};
  if (!ReadState(response, size, result, header)) return false;
  if ((header.flags & SnapshotAvailable) && result.input_revision != outbound.request_id)
    return false;
  if (request.command == Command::Key && (header.flags & PlacementAvailable)) {
    if (auto prior = placement_pipe_.exchange(pipe_guard.release())) CloseHandle(prior);
  }
  return true;
}

}  // namespace hanlin
