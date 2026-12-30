#include "CandidateMenu.h"
#include "TsfObjects.h"
#include "TrayIcon.h"
#include "WanxiangLexicon.h"

#include <InputHostCompatibility.h>
#include <WeaselUI.h>
#include <rime_api.h>
#include <rime_levers_api.h>
#include <X11/keysym.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <sstream>
#include <regex>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace hanlin {
namespace {

constexpr wchar_t kHostWindowClass[] = L"HanLinEngineHost";
constexpr UINT kPresent = WM_APP + 1;
constexpr UINT kCaretLocationChanged = WM_APP + 63;
constexpr UINT kPauseForSync = WM_APP + 2;
constexpr UINT kReloadUiPreferences = WM_APP + 3;
constexpr UINT_PTR kSweepSessions = 1;
constexpr UINT_PTR kCheckAutoSync = 2;
constexpr UINT kSessionSweepInterval = 60000;
constexpr UINT kAutoSyncCheckInterval = 120000;
constexpr int32_t kRimeLockModifier = 1 << 1;
constexpr int32_t kRimeControlModifier = 1 << 2;
constexpr char kSchema[] = "wanxiang";
constexpr wchar_t kDataRevision[] = L"hanlin-data.revision";
constexpr ULONGLONG kSessionIdleTime = 5 * 60 * 1000;

namespace fs = std::filesystem;

std::wstring Wide(std::string_view text) {
  const int size = static_cast<int>(text.size());
  if (!size) return {};
  const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
  std::wstring wide(units, L'\0');
  if (units) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, wide.data(), units);
  return wide;
}

std::wstring Wide(const char* text) { return text ? Wide(std::string_view(text)) : std::wstring(); }

std::string Utf8(const std::wstring& text) {
  const int size = static_cast<int>(text.size());
  if (!size) return {};
  const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
  std::string utf8(bytes, '\0');
  if (bytes) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, utf8.data(), bytes, nullptr, nullptr);
  return utf8;
}

std::wstring RegistryPath(const wchar_t* key, const wchar_t* value) {
  DWORD size = 0;
  if (RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_SZ, nullptr, nullptr, &size)) return {};
  std::wstring text(size / sizeof(wchar_t), L'\0');
  if (RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_SZ, nullptr, text.data(), &size)) return {};
  const auto terminator = text.find(L'\0');
  if (terminator != std::wstring::npos) text.resize(terminator);
  return text;
}

std::filesystem::path KnownDirectory(REFKNOWNFOLDERID folder) {
  PWSTR app_data = nullptr;
  std::filesystem::path directory;
  if (SUCCEEDED(SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, nullptr, &app_data))) directory = app_data;
  CoTaskMemFree(app_data);
  return directory;
}

std::wstring DefaultUserDataDirectory() {
  auto directory = RegistryPath(L"Software\\HanLin", L"UserDataDir");
  if (!directory.empty()) return directory;
  const auto app_data = KnownDirectory(FOLDERID_RoamingAppData);
  return app_data.empty() ? std::wstring{} : (app_data / L"HanLin").wstring();
}

bool AddCandidateFilter(const fs::path& shared, const fs::path& personal) {
  std::error_code error;
  if (!fs::exists(shared / L"lua/hanlin_candidate_rules.lua", error)) return !error;
  const auto path = personal / L"wanxiang.custom.yaml";
  if (!fs::exists(path, error)) return !error;
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  std::string config((std::istreambuf_iterator<char>(file)), {});
  file.close();
  const std::regex patch_line(R"((^|\n)patch:[ \t]*(?:#[^\r\n]*)?\r?\n)");
  if (!std::regex_search(config, patch_line)) return true;
  const auto newline = config.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  const auto add = [&](const std::string& section, const std::string& component) {
    if (config.find(component) != std::string::npos) return false;
    const std::regex sequence("(^|\n)( +)[\"']?" + section + "[\"']?:[ \t]*(?:#[^\r\n]*)?\r?\n");
    std::smatch match;
    if (std::regex_search(config, match, sequence)) {
      const auto position = static_cast<size_t>(match.position() + match.length());
      const size_t indent = match[2].length();
      size_t last = position;
      std::string padding(indent + 2, ' ');
      for (size_t start = position; start < config.size();) {
        const auto end = config.find('\n', start);
        const auto body = config.find_first_not_of(' ', start);
        if (body == std::string::npos) break;
        const char token = config[body];
        if (token != '#' && token != '\r' && token != '\n') {
          if (token != '-' || body - start < indent) break;
          padding = config.substr(start, body - start);
          last = end == std::string::npos ? config.size() : end + 1;
        }
        if (end == std::string::npos) break;
        start = end + 1;
      }
      if (last && config[last - 1] != '\n') {
        config.insert(last, newline);
        last += std::char_traits<char>::length(newline);
      }
      config.insert(section == "engine/processors" ? position : last, padding + "- \"" + component + "\"" + newline);
    } else {
      std::regex_search(config, match, patch_line);
      config.insert(match.position() + match.length(), "  \"" + section + "/@next\": \"" + component + "\"" + newline);
    }
    return true;
  };
  const bool processor = add("engine/processors", "lua_processor@*hanlin_candidate_rules*P");
  const bool filter = add("engine/filters", "lua_filter@*hanlin_candidate_rules*F");
  if (!processor && !filter) return true;
  auto backup = path;
  backup += L".before-candidate-rules";
  fs::copy_file(path, backup, fs::copy_options::skip_existing, error);
  if (error) return false;
  auto pending = path;
  pending += L".pending";
  std::ofstream output(pending, std::ios::binary | std::ios::trunc);
  output << config;
  output.close();
  if (output && MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    return true;
  DeleteFileW(pending.c_str());
  return false;
}

bool PrepareUserData(const std::filesystem::path& shared, const std::filesystem::path& personal,
                     bool deploy) {
  const auto preset = shared / L"preset";
  std::error_code error;
  const bool has_preset = fs::is_directory(preset, error);
  error.clear();
  if (deploy || has_preset) fs::create_directories(personal, error);
  if (error || !fs::is_directory(personal, error)) return false;
  const auto style = personal / L"hanlin.custom.yaml";
  const auto previous_style = personal / L"weasel.custom.yaml";
  if (!fs::exists(style, error) && !error && fs::exists(previous_style, error) && !error)
    fs::copy_file(previous_style, style, fs::copy_options::skip_existing, error);
  if (error) return false;
  if (has_preset)
    fs::copy(preset, personal, fs::copy_options::recursive | fs::copy_options::skip_existing, error);
  return !error && AddCandidateFilter(shared, personal);
}

std::string ReadDataRevision(const fs::path& path) {
  char digest[65];
  std::ifstream file(path, std::ios::binary);
  file.read(digest, sizeof(digest));
  if (file.gcount() != 64 || !std::all_of(digest, digest + 64, [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F');
      })) return {};
  return std::string(digest, 64);
}

bool RemoveGeneratedCache(const fs::path& path) {
  const auto attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;
  if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
    return false;
  std::error_code error;
  fs::remove_all(path, error);
  return !error;
}

bool RecoverGeneratedCache(const fs::path& build, const fs::path& previous) {
  std::error_code error;
  if (fs::exists(build, error)) {
    RemoveGeneratedCache(previous);
    return true;
  }
  if (error) return false;
  const auto attributes = GetFileAttributesW(previous.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;
  if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
    return false;
  fs::rename(previous, build, error);
  return !error;
}

int EnableUserProfile() {
  using InstallLayoutOrTip = BOOL(WINAPI*)(LPCWSTR, DWORD);
  const auto input = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!input) return 1;
  const auto install = reinterpret_cast<InstallLayoutOrTip>(GetProcAddress(input, "InstallLayoutOrTip"));
  wchar_t tip[40]{}, profile[40]{}, language[8]{};
  StringFromGUID2(kTip, tip, static_cast<int>(std::size(tip)));
  StringFromGUID2(kProfile, profile, static_cast<int>(std::size(profile)));
  swprintf_s(language, L"0x%04x:", static_cast<unsigned int>(kLanguage));
  const auto name = std::wstring(language) + tip + profile;
  const bool enabled = install && install(name.c_str(), 0);
  FreeLibrary(input);
  return enabled ? 0 : 1;
}

bool InputIsIdle() {
  LASTINPUTINFO input{sizeof(input)};
  return GetLastInputInfo(&input) && GetTickCount() - input.dwTime >= kAutoSyncCheckInterval;
}

int StopRunningHost(bool only_if_idle = false) {
  auto window = FindWindowW(kHostWindowClass, nullptr);
  if (!window) window = FindWindowExW(HWND_MESSAGE, nullptr, kHostWindowClass, nullptr);
  if (!window) return 0;
  DWORD process_id = 0;
  GetWindowThreadProcessId(window, &process_id);
  const auto process = OpenProcess(SYNCHRONIZE, FALSE, process_id);
  if (!process) return 1;
  if (only_if_idle) {
    DWORD_PTR allowed = 0;
    if (!SendMessageTimeoutW(window, kPauseForSync, 0, 0, SMTO_ABORTIFHUNG, 1000, &allowed) || !allowed) {
      CloseHandle(process);
      return 4;
    }
  } else {
    PostMessageW(window, WM_CLOSE, 0, 0);
  }
  const auto wait = WaitForSingleObject(process, only_if_idle ? 15000 : 5000);
  CloseHandle(process);
  return wait == WAIT_OBJECT_0 ? 0 : 1;
}

// Per-session deduplication. An explicit reset invalidates the response,
// but retains the high-water mark so an old key cannot be executed again.
class InputHistory {
 public:
  bool Empty() const { return !last_.request_id; }

  bool TryReplay(const Request& request, State& reply) const {
    if (request.request_id > last_.request_id) return false;
    if (cached_ && request.request_id == last_.request_id &&
        request.command == last_.command && request.args == last_.args)
      reply = *cached_;
    else
      reply.session = request.session;
    return true;
  }

  void Remember(const Request& request, const State& reply) {
    last_ = request;
    cached_ = reply;
  }

  void Invalidate() { cached_.reset(); }

 private:
  Request last_{};
  std::optional<State> cached_;
};

struct Session {
  RimeSessionId rime;
  DWORD process;
  HWND notify_window;
  ULONGLONG last_activity;
  uint32_t menu_revision = 0;
  InputHistory history;
  std::string pending_snapshot;
  bool fresh = true;
  std::string rules_revision;
  // Correction paths are a Rime property that normally remains unchanged
  // across an input burst. Keep the parsed hints with the session so each
  // key only pays for the property read and not a map allocation/parsing pass.
  std::string correction_paths;
  std::map<std::string, std::wstring> correction_hints;
};

// All sessions read one atomically replaced preferences file. Watch its
// directory (not the old file handle) and ignore unrelated profile writes.
class CandidateRulesRevision {
 public:
  ~CandidateRulesRevision() {
    if (changes_ != INVALID_HANDLE_VALUE) FindCloseChangeNotification(changes_);
  }

  void Watch(const fs::path& profile) {
    path_ = profile / L"hanlin_candidate_rules.tsv";
    changes_ = FindFirstChangeNotificationW(profile.c_str(), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
        FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
    Refresh();
  }

  void Publish(RimeApi* api, Session& session) {
    if (changes_ == INVALID_HANDLE_VALUE || revision_.empty()) {
      Refresh();
    } else if (WaitForSingleObject(changes_, 0) != WAIT_TIMEOUT) {
      // Rearm before reading attributes so a concurrent replacement is seen.
      if (!FindNextChangeNotification(changes_)) {
        FindCloseChangeNotification(changes_);
        changes_ = INVALID_HANDLE_VALUE;
      }
      Refresh();
    }
    if (revision_ != session.rules_revision) {
      api->set_property(session.rime, "hanlin_rules_revision", revision_.c_str());
      session.rules_revision = revision_;
    }
  }

  void Refresh() {
    const auto file = CreateFileW(path_.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      // An empty revision tells Lua to retry rather than cache a read error.
      revision_ = GetLastError() == ERROR_FILE_NOT_FOUND ? "missing" : "";
      return;
    }
    // Sync tools can restore the same length and last-write timestamp.
    // ChangeTime also tracks replacements and metadata updates on NTFS.
    FILE_BASIC_INFO info{};
    const bool known = GetFileInformationByHandleEx(file, FileBasicInfo, &info, sizeof(info));
    CloseHandle(file);
    if (!known || !info.ChangeTime.QuadPart) {
      revision_.clear();
      return;
    }
    revision_ = std::to_string(info.ChangeTime.QuadPart) + "." +
                std::to_string(info.LastWriteTime.QuadPart);
  }

 private:
  fs::path path_;
  HANDLE changes_ = INVALID_HANDLE_VALUE;
  std::string revision_;
};

HWND ClientWindow(int32_t low, int32_t high) {
  const auto id = static_cast<uint64_t>(static_cast<uint32_t>(low)) |
      (static_cast<uint64_t>(static_cast<uint32_t>(high)) << 32);
  return reinterpret_cast<HWND>(static_cast<uintptr_t>(id));
}

bool IsOwnedClientWindow(HWND window, DWORD process) {
  wchar_t name[64]{};
  DWORD owner = 0;
  return GetWindowThreadProcessId(window, &owner) && owner == process &&
      GetClassNameW(window, name, 64) && std::wstring_view(name) == kClientWindowClass;
}

// Keep file opens, antivirus scans and writes off the input/UI thread.
// Only dates and aggregate character counts cross the thread boundary.
class TypingLog {
 public:
  void Start(const fs::path& profile) {
    worker_ = std::thread([this, path = profile / L"stats.log"] {
      bool newline = false;
      {
        std::ifstream history(path, std::ios::binary | std::ios::ate);
        if (history && history.tellg() > 0) {
          history.seekg(-1, std::ios::end);
          newline = history.get() != '\n';
        }
      }
      std::map<std::string, uint64_t> batch;
      for (;;) {
        {
          std::unique_lock lock(mutex_);
          changed_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
          if (pending_.empty()) return;
          pending_.swap(batch);
        }
        std::ofstream log(path, std::ios::binary | std::ios::app);
        if (log) {
          if (newline) log << '\n';
          for (const auto& [day, count] : batch) log << day << '\t' << count << '\n';
          newline = false;
        }
        batch.clear();
      }
    });
  }

  void Add(const char* day, uint64_t count) {
    {
      std::lock_guard lock(mutex_);
      pending_[day] += count;
    }
    changed_.notify_one();
  }

  ~TypingLog() {
    if (!worker_.joinable()) return;
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    changed_.notify_one();
    worker_.join();
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::map<std::string, uint64_t> pending_;
  bool stopping_ = false;
  std::thread worker_;
};

static void FillCandidates(weasel::Context& context, const State& state, bool show_preedit) {
  if (show_preedit && !state.preedit.empty()) {
    context.preedit.str = state.preedit;
    weasel::TextAttribute cursor;
    cursor.range.cursor = static_cast<int>((std::min)(static_cast<size_t>(state.caret), state.preedit.size()));
    context.preedit.attributes.push_back(cursor);
  }
  context.cinfo.currentPage = static_cast<int>(state.page);
  context.cinfo.is_last_page = state.last_page;
  context.cinfo.highlighted = static_cast<int>(state.selection);
  for (size_t i = 0; i < state.candidates.size(); ++i) {
    const auto& item = state.candidates[i];
    context.cinfo.candies.emplace_back().str = item.text;
    auto& comment = context.cinfo.comments.emplace_back();
    if (!CandidateMenu::IsDetail(state, i)) comment.str = item.comment;
    context.cinfo.labels.emplace_back().str = item.label;
  }
}

// The popup thread owns its windows, menu and graphics resources. Only the
// newest display snapshot crosses threads. Commits stay on the engine thread.
class PopupRenderer {
 public:
  ~PopupRenderer() {
    if (worker_.joinable()) {
      SetEvent(stop_);
      worker_.join();
    }
    if (stop_) CloseHandle(stop_);
    if (changed_) CloseHandle(changed_);
  }

  void Start(const weasel::UIStyle& style) {
    if (!stop_ || !changed_) throw std::runtime_error("popup event creation failed");
    SetStyle(style);
    worker_ = std::thread([this] {
      const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      Run();
      if (SUCCEEDED(initialized)) CoUninitialize();
    });
  }

  void SetStyle(const weasel::UIStyle& style) {
    std::lock_guard lock(mutex_);
    style_ = style;
    SetEvent(changed_);
  }

  void ForegroundChanged() {
    std::lock_guard lock(mutex_);
    if (visible_) SetEvent(changed_);
  }

  void Submit(const State& state, HWND target, RECT caret, int flags, bool dirty) {
    Frame next{state, target, caret, flags, dirty};
    std::lock_guard lock(mutex_);
    if (!state.composing && !visible_) return;
    visible_ = state.composing;
    if (pending_ && pending_->dirty) next.dirty = true;
    pending_ = std::move(next);
    SetEvent(changed_);
  }

 private:
  struct Frame {
    State state;
    HWND target;
    RECT caret;
    int flags;
    bool dirty;
  };

  void Run() {
    Surface surface;
    HANDLE events[] = {stop_, changed_};
    for (;;) {
      const auto wait = MsgWaitForMultipleObjectsEx(2, events, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
      if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED) return;
      if (wait == WAIT_OBJECT_0 + 1) {
        std::optional<Frame> frame;
        std::optional<weasel::UIStyle> style;
        {
          std::lock_guard lock(mutex_);
          frame.swap(pending_);
          style.swap(style_);
        }
        if (style) {
          surface.ui_.style() = *style;
          surface.ui_.Refresh();
        }
        surface.candidate_menu_.CheckForeground();
        if (frame) surface.Present(*frame);
      }
      MSG message{};
      for (int i = 0; i < 32 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i) {
        if (message.message == WM_QUIT) return;
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
    }
  }

  HANDLE stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE changed_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  std::mutex mutex_;
  std::optional<Frame> pending_;
  std::optional<weasel::UIStyle> style_;
  bool visible_ = false;
  std::thread worker_;

  struct Surface {
    weasel::UI ui_;
    hanlin::CandidateMenu candidate_menu_;
    HWND target_ = nullptr;
    uint32_t rendered_menu_revision_ = 0;

    Surface() {
      ui_.InServer() = true;
      ui_.SetUICallBack([this](size_t* select, size_t* highlight, bool* next, bool* scroll_next) {
        if (!rendered_menu_revision_) return;
        const auto window = target_;
        if (!window) return;
        const auto post = [&](Command command, size_t value) {
          PostMessageW(window, kCandidateAction, rendered_menu_revision_,
                       MAKELPARAM(static_cast<WORD>(command), static_cast<WORD>(value)));
        };
        if (select) post(Command::Select, *select);
        else if (highlight) post(Command::Highlight, *highlight);
        else if (next || scroll_next) post(Command::Page, !(next ? *next : *scroll_next));
      });
      ui_.candidate_menu = [this](size_t index, POINT point) { CandidateMenu(index, point); };
    }

    void CandidateMenu(size_t index, POINT point) {
      const auto revision = rendered_menu_revision_;
      const auto target = target_;
      if (!revision) return;
      const auto panel = ui_.panel_hwnd();
      if (!target || !panel) return;
      candidate_menu_.Show(panel, point, index, [this, target, revision, index](unsigned action) {
        if (revision == rendered_menu_revision_)
          PostMessageW(target, kCandidateAction, revision, MAKELPARAM(
              static_cast<WORD>(Command::CandidatePreference), static_cast<WORD>(index | (action << 8))));
      });
      candidate_menu_.WatchOutsideClicks();
    }

    void Present(const Frame& frame) {
      const auto& state = frame.state;
      const auto placement_flags = frame.flags;
      target_ = frame.target;
      if (state.menu_revision != rendered_menu_revision_ || !state.composing)
        candidate_menu_.Update(state);
      if (!state.composing) {
        rendered_menu_revision_ = 0;
        ui_.Hide();
        return;
      }
      const bool needs_window = !ui_.panel_hwnd();
      if (needs_window && !ui_.Create(nullptr)) return;
      if (frame.dirty || needs_window || !ui_.IsShown() || state.menu_revision != rendered_menu_revision_) {
        weasel::Context context;
        FillCandidates(context, state, !(placement_flags & kInlinePlacement) &&
            (!state.inline_preedit || (placement_flags & kDetachedPlacement)));
        weasel::Status status;
        status.composing = state.composing;
        status.ascii_mode = state.ascii;
        ui_.Update(context, status);
      }
      ui_.UpdateInputPosition(frame.caret, (placement_flags & kCenterPlacement) != 0);
      ui_.Show();
      rendered_menu_revision_ = state.menu_revision;
    }

  };
};

class EngineHost {
 public:
  ~EngineHost() {
    active_host_ = nullptr;
    for (auto hook : caret_hooks_)
      if (hook) UnhookWinEvent(hook);
    Finalize();
    if (module_) FreeLibrary(module_);
  }

  bool Load(const fs::path& engine) {
    module_ = LoadLibraryExW(engine.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module_) return false;
    const auto get_api = reinterpret_cast<decltype(&rime_get_api)>(GetProcAddress(module_, "rime_get_api"));
    if (!get_api) return false;
    api_ = get_api();
    return api_ != nullptr;
  }

  void Initialize(const std::wstring& shared, const std::wstring& personal, bool deploy,
                  const fs::path& staging = {}) {
    personal_ = personal;
    const auto shared_utf8 = Utf8(shared);
    const auto personal_utf8 = Utf8(personal);
    const auto staging_utf8 = Utf8(staging.wstring());
    RIME_STRUCT(RimeTraits, traits);
    traits.shared_data_dir = shared_utf8.c_str();
    traits.user_data_dir = personal_utf8.c_str();
    if (!staging_utf8.empty()) traits.staging_dir = staging_utf8.c_str();
    traits.app_name = "rime.hanlin";
    traits.distribution_name = "HanLin";
    traits.distribution_code_name = "HanLin";
    traits.min_log_level = 2;
    if (!setup_) {
      api_->setup(&traits);
      setup_ = true;
    }
    if (deploy) api_->deployer_initialize(&traits);
    else api_->initialize(&traits);
    initialized_ = true;
  }

  void Finalize() {
    FlushRelearned();
    if (initialized_) api_->finalize();
    initialized_ = false;
  }

  bool Deploy(bool full = true) {
    if (!ConfigureSchemaList() || !MigrateSettings()) return false;
    if (full) {
      if (!api_->deploy()) return false;
    } else if (!RIME_API_AVAILABLE(api_, run_task) || !api_->run_task("workspace_update")) {
      return false;
    }
    return HasSchema() && api_->deploy_config_file("hanlin.yaml", "config_version");
  }

  bool UpdateInstallation() const {
    return RIME_API_AVAILABLE(api_, run_task) && api_->run_task("installation_update");
  }

  bool HasSchema() const {
    RimeConfig schema{};
    if (!api_->schema_open(kSchema, &schema)) return false;
    const char* id = api_->config_get_cstring(&schema, "schema/schema_id");
    const bool available = id && std::string_view(id) == kSchema;
    api_->config_close(&schema);
    return available;
  }

  // Run the real filter chain against an isolated preview profile. No key
  // is confirmed and this process does not open the desktop transport.
  int PreviewPinyin(const fs::path& profile) {
    std::ifstream source(profile / L"pinyin.txt");
    std::string input;
    if (!std::getline(source, input) || input.empty() || input.size() > 96 ||
        input.find_first_not_of("abcdefghijklmnopqrstuvwxyz'") != std::string::npos)
      return 2;
    auto id = CreateRimeSession();
    if (!id) return 1;
    api_->set_option(id, "ascii_mode", false);
    sessions_.emplace(1, Session{id, GetCurrentProcessId(), nullptr, GetTickCount64()});
    if (!api_->set_input(id, input.c_str())) return 1;
    auto state = Snapshot(1, true);
    std::ostringstream report;
    report << input << "\n";
    for (auto& candidate : state.candidates) report << Utf8(candidate.text) << "\n";
    report << "\n" << Property(id, "hanlin_paths");
    api_->clear_composition(id);
    api_->destroy_session(id);
    sessions_.clear();
    const auto bytes = report.str();
    DWORD sent = 0;
    return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), bytes.data(),
                     static_cast<DWORD>(bytes.size()), &sent, nullptr) &&
           sent == bytes.size() ? 0 : 1;
  }

  bool PrepareFirstSession() {
    prepared_session_ = CreateRimeSession();
    return prepared_session_ != 0;
  }

  const RimeLeversApi* Levers() const {
    const auto module = api_->find_module("levers");
    return module && module->get_api
        ? reinterpret_cast<const RimeLeversApi*>(module->get_api()) : nullptr;
  }

  bool ConfigureSchemaList() {
    RimeConfig config{};
    if (api_->user_config_open("default.custom", &config)) {
      const auto schema = api_->config_get_cstring(&config, "patch/schema_list/@0/schema");
      const bool ready = schema && std::string_view(schema) == kSchema &&
          api_->config_list_size(&config, "patch/schema_list") == 1;
      api_->config_close(&config);
      if (ready) return true;
    }

    const auto levers = Levers();
    if (!levers || !RIME_API_AVAILABLE(levers, customize_item)) return false;
    const auto file = fs::path(personal_) / L"default.custom.yaml";
    std::error_code error;
    const bool exists = fs::exists(file, error);
    if (error) return false;
    if (exists) {
      fs::copy_file(file, fs::path(personal_) / L"default.custom.yaml.pre-wanxiang.bak",
                    fs::copy_options::skip_existing, error);
      if (error) return false;
    }

    auto* settings = levers->custom_settings_init("default", "HanLin");
    if (!settings) return false;
    const bool loaded = levers->load_settings(settings);
    RimeConfig list{};
    const bool initialized = api_->config_init(&list);
    const auto selection = std::string("- schema: ") + kSchema;
    const bool updated = (loaded || !exists) && initialized &&
        api_->config_load_string(&list, selection.c_str()) &&
        levers->customize_item(settings, "schema_list", &list) &&
        levers->save_settings(settings);
    if (initialized) api_->config_close(&list);
    levers->custom_settings_destroy(settings);
    return updated;
  }

  bool RestoreUserDict(const fs::path& snapshot) {
    const auto levers = Levers();
    return levers && RIME_API_AVAILABLE(levers, restore_user_dict) &&
        levers->restore_user_dict(Utf8(snapshot.wstring()).c_str());
  }

  fs::path ExportUserDict(const char* name) {
    const auto levers = Levers();
    if (!levers || !RIME_API_AVAILABLE(levers, backup_user_dict) ||
        !levers->backup_user_dict(name)) return {};
    char directory[32768]{};
    api_->get_user_data_sync_dir(directory, sizeof(directory));
    if (!directory[0]) return {};
    // The librime path accessor uses filesystem::path::string(), which is
    // encoded in the Windows native code page. Rime's file arguments use UTF-8.
    return fs::path(directory) / (Wide(name) + L".userdb.txt");
  }

  bool MigrateSettings() {
    RimeConfig current{}, previous{};
    const bool has_current = api_->user_config_open("wanxiang.custom", &current);
    Bool value = False;
    const bool already_configured = has_current && api_->config_get_bool(&current, "patch/stats_enabled", &value);
    if (has_current) api_->config_close(&current);
    if (already_configured || !api_->user_config_open("rime_ice.custom", &previous)) return true;
    const bool enabled = api_->config_get_bool(&previous, "patch/stats_enabled", &value) && value;
    api_->config_close(&previous);
    if (!enabled) return true;
    const auto levers = Levers();
    if (!levers) return false;
    auto* settings = levers->custom_settings_init("wanxiang.schema", "HanLin");
    if (!settings) return false;
    std::error_code error;
    const bool exists = fs::exists(fs::path(personal_) / L"wanxiang.custom.yaml", error);
    const bool updated = !error && (levers->load_settings(settings) || !exists) &&
        levers->customize_bool(settings, "stats_enabled", True) && levers->save_settings(settings);
    levers->custom_settings_destroy(settings);
    return updated;
  }

  void ReloadUiPreferences() {
    ReadStyle();
    popup_.SetStyle(style_);
    mode_ui_.style() = style_;
  }

  void AttachWindow(HWND window, HINSTANCE image, const fs::path& directory,
                    const std::wstring& shared, const std::wstring& personal, bool enable_tray) {
    window_ = window;
    active_host_ = this;
    install_directory_ = directory;
    shared_directory_ = shared;
    show_tray_ = enable_tray;
    rules_.Watch(personal_);
    SetTimer(window, kCheckAutoSync, kAutoSyncCheckInterval, nullptr);
    const DWORD events[] = {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_FOCUS, EVENT_SYSTEM_FOREGROUND};
    for (size_t i = 0; i < std::size(events); ++i)
      caret_hooks_[i] = SetWinEventHook(events[i], events[i], nullptr, CaretLocationEvent,
          0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    ReadStyle();
    RimeConfig schema{};
    if (api_->schema_open(kSchema, &schema)) {
      Bool enabled = False;
      record_stats_ = api_->config_get_bool(&schema, "stats_enabled", &enabled) && enabled;
      api_->config_close(&schema);
    }
    if (record_stats_) typing_log_.Start(personal_);
    popup_.Start(style_);
    tray_ = std::make_unique<TrayIcon>(window, image, directory, shared, personal, enable_tray);
  }

  // Use the same lock and atomic replacement as the preferences window. Always
  // re-read inside the lock so a new pin or weight wins over an old reset.
  template <class Edit>
  bool EditCandidateRules(Edit edit) {
    const auto path = personal_ / L"hanlin_candidate_rules.tsv";
    const auto lock_path = fs::path(personal_) / L".hanlin-candidate-rules.lock";
    const auto guard = CreateFileW(lock_path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (guard == INVALID_HANDLE_VALUE) return false;
    std::unique_ptr<void, decltype(&CloseHandle)> lock(guard, CloseHandle);
    std::vector<std::string> records;
    std::error_code error;
    if (fs::exists(path, error)) {
      std::ifstream source(path, std::ios::binary);
      if (!source) return false;
      for (std::string line; std::getline(source, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        records.push_back(std::move(line));
      }
      if (!source.eof() || source.bad()) return false;
    }
    if (error) return false;
    if (!edit(records)) return true;
    auto stage = path;
    stage += L".tmp";
    std::ofstream file(stage, std::ios::binary | std::ios::trunc);
    for (const auto& record : records) file << record << '\n';
    file.close();
    const bool saved = file && MoveFileExW(stage.c_str(), path.c_str(),
                                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!saved) DeleteFileW(stage.c_str());
    else rules_.Refresh();
    return saved;
  }

  void RestoreRelearned(RimeSessionId id) {
    const auto learned = Property(id, "hanlin_relearned");
    if (!learned.empty()) {
      std::istringstream words(learned);
      for (std::string word; std::getline(words, word, '\t');)
        if (!word.empty()) pending_restores_.insert(word);
      api_->set_property(id, "hanlin_relearned", "");
    }
    FlushRelearned();
  }

  // All sessions share the profile. Retry a busy settings file on the next
  // commit, including when the originating application has already closed.
  void FlushRelearned() {
    if (pending_restores_.empty()) return;
    const bool saved = EditCandidateRules([&](std::vector<std::string>& records) {
      const auto end = std::remove_if(records.begin(), records.end(), [&](const std::string& line) {
        std::istringstream fields(line);
        std::string key, text, mode;
        int weight = 0, pin = 0;
        if (!std::getline(fields, key, '\t') || !std::getline(fields, text, '\t') ||
            !(fields >> weight >> pin) || !pending_restores_.count(text)) return false;
        fields >> mode;
        return weight == -1000 || (weight == 0 && pin == 0 && mode == "relearn");
      });
      if (end == records.end()) return false;
      records.erase(end, records.end());
      return true;
    });
    if (saved) pending_restores_.clear();
  }

  bool ChangeCandidatePreference(Session& session, int value) {
    const auto id = session.rime;
    const auto index = static_cast<size_t>(value & 0xff);
    const int action = value >> 8;
    if (index >= frame_.candidates.size() || !api_->get_input)
      return false;
    const auto* input = api_->get_input(id);
    if (!input) return false;
    const std::string code(input), word = Utf8(frame_.candidates[index].text);
    const auto valid = [](const std::string& field) {
      return !field.empty() && field.find_first_of("\t\r\n") == std::string::npos;
    };
    if (!valid(code) || !valid(word)) return false;
    if (action == 6 || action == 7) {
      if (!(frame_.correction_mask & (uint64_t{1} << index))) return false;
      api_->set_property(id, "hanlin_action", ((action == 6 ? "-" : "+") + word).c_str());
      return api_->process_key(id, XK_F35, kRimeControlModifier) != 0;
    }
    if (action < 1 || (action > 4 && action < 11) || action > 19) return false;
    const bool saved = EditCandidateRules([&](std::vector<std::string>& records) {
      int weight = 0, pin = 0;
      std::vector<std::string> retained;
      for (auto& line : records) {
        std::istringstream fields(line);
        std::string key, text;
        int stored_weight = 0, stored_pin = 0;
        if (std::getline(fields, key, '\t') && std::getline(fields, text, '\t') &&
            (fields >> stored_weight >> stored_pin) && key == code) {
          if (text == word) {
            weight = stored_weight == -1000 ? 0 : stored_weight;
            pin = stored_pin;
            continue;
          }
          if (action >= 11 && action <= 19 && stored_pin == action - 10) {
            line = key + "\t" + text + "\t" + std::to_string(stored_weight) + "\t0";
          }
        }
        retained.push_back(std::move(line));
      }
      records = std::move(retained);
      if (action == 3) {
        records.push_back(code + "\t" + word + "\t0\t0\trelearn");
      } else if (action != 4) {
        if (action >= 11) pin = action - 10;
        else weight = std::clamp(std::clamp(weight, -100, 100) + (action == 1 ? 5 : -5), -100, 100);
        if (weight || pin)
          records.push_back(code + "\t" + word + "\t" + std::to_string(weight) + "\t" + std::to_string(pin));
      }
      return true;
    });
    if (!saved) return false;
    rules_.Publish(api_, session);
    if (action == 3) {
      pending_restores_.erase(word);
      api_->highlight_candidate_on_current_page(id, index);
      api_->set_property(id, "hanlin_reset_candidate", word.c_str());
    }
    api_->process_key(id, XK_F35, kRimeControlModifier);
    return true;
  }

  bool HandleTrayMessage(UINT message, WPARAM word, LPARAM data) {
    return tray_ && tray_->Handle(message, word, data);
  }

  void CloseTray() { tray_.reset(); }

  bool PauseForSync() {
    if (!InputIsIdle() || frame_.composing) return false;
    return PostMessageW(window_, WM_CLOSE, 0, 0) != FALSE;
  }

  void CheckAutoSync() {
    if (!InputIsIdle() || frame_.composing) return;
    if (AutoWorkDue(L".hanlin-wanxiang-checked", L".hanlin-wanxiang-attempt",
                    L".hanlin-wanxiang-auto-off", std::chrono::hours(24))) {
      LaunchAutoWork(L"update-lexicon");
      return;
    }
    std::error_code error;
    if (!fs::is_regular_file(personal_ / L".hanlin-sync.json", error) ||
        fs::exists(personal_ / L".hanlin-auto-sync-off", error) || error)
      return;
    SYSTEMTIME today{};
    GetLocalTime(&today);
    char day[12]{};
    sprintf_s(day, "%04u-%02u-%02u", static_cast<unsigned>(today.wYear),
              static_cast<unsigned>(today.wMonth), static_cast<unsigned>(today.wDay));
    std::ifstream stamp(personal_ / L".hanlin-auto-sync-day");
    std::string last;
    if (std::getline(stamp, last) && last == day) return;
    stamp.close();
    if (!AutoWorkDue(nullptr, L".hanlin-auto-sync-attempt", nullptr, std::chrono::hours(24))) return;
    LaunchAutoWork(L"sync");
  }

  bool AutoWorkDue(const wchar_t* stamp, const wchar_t* attempt, const wchar_t* disabled,
                   std::chrono::hours interval) const {
    std::error_code error;
    if (disabled && (fs::exists(personal_ / disabled, error) || error)) return false;
    const auto now = fs::file_time_type::clock::now();
    if (stamp) {
      const auto checked = fs::last_write_time(personal_ / stamp, error);
      if (!error && now - checked < interval) return false;
    }
    const auto attempted = fs::last_write_time(personal_ / attempt, error);
    return error || now - attempted >= std::chrono::minutes(10);
  }

  void LaunchAutoWork(const wchar_t* action) {
    std::error_code error;
    const auto script = install_directory_ / L"Sync-HanLin.ps1";
    if (!fs::is_regular_file(script, error)) return;
    wchar_t programs[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, SHGFP_TYPE_CURRENT, programs)))
      return;
    auto pwsh = fs::path(programs) / L"PowerShell" / L"7" / L"pwsh.exe";
    if (!fs::is_regular_file(pwsh, error)) {
      wchar_t local[MAX_PATH]{};
      if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, local)))
        return;
      pwsh = fs::path(local) / L"Microsoft" / L"WindowsApps" / L"pwsh.exe";
      if (GetFileAttributesW(pwsh.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    }
    const auto quote = [](const std::wstring& arg) { return L"\"" + arg + L"\""; };
    auto arguments = quote(pwsh.wstring()) + L" -NoProfile -NonInteractive -File " +
        quote(script.wstring()) + L" " + action + L" -Automatic -UserData " + quote(personal_.wstring()) +
        L" -HostPath " + quote((install_directory_ / L"HanLinHost.exe").wstring()) +
        L" -SharedData " + quote(shared_directory_);
    if (show_tray_) arguments += L" -ResumeTray";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(pwsh.c_str(), arguments.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, install_directory_.c_str(), &startup, &process)) {
      CloseHandle(process.hThread);
      CloseHandle(process.hProcess);
    }
  }

  State& Dispatch(const Request& request, DWORD process, State& reply) {
    if (request.command == Command::Health) {
      reply.handled = true;
      return reply;
    }
    if (request.command == Command::OpenTrayMenu) {
      const auto window = ClientWindow(request.args[2], request.args[3]);
      reply.handled = tray_ && IsOwnedClientWindow(window, process) &&
          tray_->RequestMenu({request.args[0], request.args[1]});
      return reply;
    }
    if (request.command == Command::Open) return reply = Open(request, process);
    const auto it = sessions_.find(request.session);
    if (it == sessions_.end() || it->second.process != process) return reply;
    auto& session = it->second;
    session.last_activity = GetTickCount64();
    // A lost reply can be retried after traffic from another app or a layout update.
    const bool tracked = request.request_id && (request.command == Command::Key ||
        request.command == Command::SetAscii || request.command == Command::Select);
    if (tracked && session.history.TryReplay(request, reply)) return reply;
    if (request.command == Command::Key || request.command == Command::Select ||
        request.command == Command::RestoreChunk || request.command == Command::RestoreSpelling ||
        request.command == Command::CandidatePreference || request.command == Command::Page)
      rules_.Publish(api_, session);
    if (request.command == Command::Key || request.command == Command::Blur ||
        request.command == Command::Clear || request.command == Command::Select) {
      session.fresh = false;
      session.pending_snapshot.clear();
    }
    auto& result = Execute(request, session, it, reply);
    if (tracked) session.history.Remember(request, result);
    return result;
  }

  State& Execute(const Request& request, Session& session,
                 std::map<uint64_t, Session>::iterator it, State& reply) {
    const bool menu_action = request.command == Command::Select || request.command == Command::Highlight ||
        request.command == Command::Page || request.command == Command::CandidatePreference ||
        (request.command == Command::Clear && request.args[1]);
    if (menu_action && (active_ != request.session || !session.menu_revision ||
                        session.menu_revision != static_cast<uint32_t>(request.args[1]))) {
      reply.session = request.session;
      reply.has_caret = active_ == request.session && has_caret_;
      return reply;
    }
    const auto id = session.rime;
    bool handled = true;
    bool show_mode_tip = false;
    switch (request.command) {
      case Command::Close:
        RemoveSession(it);
        return reply;
      case Command::Blur:
        // A focus boundary must retire the spelling even without a preceding Clear.
        session.history.Invalidate();
        api_->clear_composition(id);
        if (active_ == request.session) Blur();
        session.menu_revision = 0;
        return reply = Snapshot(request.session, handled);
      case Command::Focus:
        SetActive(request.session);
        if (global_ascii_) api_->set_option(id, "ascii_mode", ascii_);
        break;
      case Command::RestoreChunk: {
        // Version 3 keeps the fixed request layout. A partial transfer never
        // changes the engine. Only a complete, ordered snapshot is applied.
        const uint32_t info = static_cast<uint32_t>(request.args[4]);
        const size_t offset = info & 0xffff, length = (info >> 16) & 0xff;
        auto& pending = session.pending_snapshot;
        if (!session.fresh || session.menu_revision || api_->get_option(id, "ascii_mode") ||
            !length || length > kChunkBytes || offset != pending.size() ||
            offset + length > kSnapshotBytes || (info >> 25)) {
          pending.clear();
          return reply;
        }
        for (size_t i = 0; i < length; ++i) {
          const auto byte = static_cast<unsigned char>(
              static_cast<uint32_t>(request.args[i / 4]) >> (8 * (i % 4)));
          if (byte < 32 || byte > 126) {
            pending.clear();
            return reply;
          }
          pending.push_back(static_cast<char>(byte));
        }
        if (!(info & kLastChunk)) {
          reply.session = request.session;
          reply.handled = true;
          return reply;
        }
        session.fresh = false;
        api_->set_property(id, "hanlin_restore", pending.c_str());
        const bool valid = Property(id, "hanlin_snapshot") == pending;
        pending.clear();
        if (!valid) api_->clear_composition(id);
        return reply = Snapshot(request.session, valid);
      }
      case Command::RestoreSpelling: {
        // Restore raw input only into a fresh session, without simulating keys.
        if (!session.fresh || !session.history.Empty() || session.menu_revision ||
            !RIME_API_AVAILABLE(api_, set_input) || api_->get_option(id, "ascii_mode")) return reply;
        std::string spelling;
        session.fresh = false;
        for (size_t i = 0; i < kLegacySpellingBytes; ++i) {
          const auto ch = static_cast<unsigned char>(
              static_cast<uint32_t>(request.args[i / 4]) >> (8 * (i % 4)));
          if (!ch) break;
          if (ch < 'a' || ch > 'z') return reply;
          spelling.push_back(static_cast<char>(ch));
        }
        if (spelling.empty() || !api_->set_input(id, spelling.c_str())) return reply;
        return reply = Snapshot(request.session, true);
      }
      case Command::RenderPanel:
        RenderPanel(request, reply);
        return reply;
      case Command::MoveModeTip: {
        reply.session = request.session;
        const LONG x = request.args[0], y = request.args[1];
        if (active_ != request.session || x == LONG_MAX || y == LONG_MIN) return reply;
        const RECT caret{x, y - 1, x + 1, y};
        if (!input_host::RectTouchesMonitor(caret)) return reply;
        if (mode_tip_anchor_) {
          mode_tip_anchor_ = caret;
          mode_tip_centered_ = false;
        } else if (mode_ui_.IsCountingDown()) {
          mode_follow_ = caret;
          SchedulePresent();
        }
        return reply;
      }
      case Command::Place:
        return reply = Place(request);
      case Command::Clear:
        session.history.Invalidate();
        api_->clear_composition(id);
        break;
      case Command::SetAscii: {
        const bool next = request.args[0] != 0;
        const bool before = api_->get_option(id, "ascii_mode") != 0;
        if (next && !before) api_->clear_composition(id);
        api_->set_option(id, "ascii_mode", next);
        if (global_ascii_) ascii_ = next;
        show_mode_tip = request.args[1] && next != before;
        if (show_mode_tip) SetActive(request.session);
        break;
      }
      case Command::Key: {
        SetActive(request.session);
        if (global_ascii_ && !!api_->get_option(id, "ascii_mode") != ascii_)
          api_->set_option(id, "ascii_mode", ascii_);
        const bool shift = request.args[0] == XK_Shift_L || request.args[0] == XK_Shift_R;
        const bool before = api_->get_option(id, "ascii_mode") != 0;
        if (before && !shift) {
          handled = false;
          break;
        }
        // Rime matches editing bindings exactly. Caps Lock affects letters only.
        const bool backspace = request.args[0] == XK_BackSpace;
        const auto modifiers = backspace ? request.args[1] & ~kRimeLockModifier : request.args[1];
        if (backspace && modifiers == kRimeControlModifier) {
          // Rime's schema default only removes one syllable. Clear the full
          // composition here so local or synced schemas cannot change this shortcut.
          RIME_STRUCT(RimeStatus, status);
          handled = api_->get_status(id, &status) != 0;
          if (handled) {
            handled = status.is_composing != 0;
            api_->free_status(&status);
          }
          if (handled) api_->clear_composition(id);
        } else {
          handled = api_->process_key(id, request.args[0], modifiers) != 0;
        }
        if (shift || global_ascii_) {
          const bool mode = api_->get_option(id, "ascii_mode") != 0;
          show_mode_tip = shift && mode != before && !(request.args[2] & 1);
          if (global_ascii_) {
            if (style_.ssf_enabled && !shift && mode != ascii_)
              api_->set_option(id, "ascii_mode", ascii_);
            else
              ascii_ = mode;
          }
        }
        break;
      }
      case Command::Select:
        if (request.args[0] < 0 || request.args[0] >= static_cast<int32_t>(kMaxCandidates)) return reply;
        handled = Select(id, request.args[0]);
        break;
      case Command::Highlight:
        if (request.args[0] < 0 || request.args[0] >= static_cast<int32_t>(kMaxCandidates)) return reply;
        handled = api_->highlight_candidate_on_current_page(id, request.args[0]) != 0;
        break;
      case Command::Page:
        handled = api_->process_key(id, request.args[0] ? XK_Page_Up : XK_Page_Down, 0) != 0;
        break;
      case Command::CandidatePreference:
        handled = ChangeCandidatePreference(session, request.args[0]);
        break;
      default:
        return reply;
    }
    auto& state = active_ == request.session ? frame_ : reply;
    state = Snapshot(request.session, handled);
    if (state.candidates.empty()) {
      session.menu_revision = 0;
    } else if (!session.menu_revision || request.command != Command::Highlight) {
      if (!++next_menu_revision_) ++next_menu_revision_;
      session.menu_revision = next_menu_revision_;
    }
    state.menu_revision = session.menu_revision;
    if (active_ == request.session) {
      if (show_mode_tip) {
        mode_follow_.reset();
        const int32_t feedback = request.args[request.command == Command::SetAscii ? 1 : 2];
        const LONG x = request.args[3], y = request.args[4];
        const RECT caret{x, y - 1, x + 1, y};
        MONITORINFO monitor{sizeof(monitor)};
        const auto foreground = GetForegroundWindow();
        mode_tip_centered_ = !(feedback & kModeTipAtCaret) || !input_host::RectTouchesMonitor(caret);
        if (!mode_tip_centered_)
          mode_tip_anchor_ = caret;
        else if (foreground && GetMonitorInfoW(MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST), &monitor))
          mode_tip_anchor_ = input_host::LowerCenterAnchor(monitor.rcWork, 72);
      }
      frame_changed_ = true;
      SchedulePresent();
    }
    return state;
  }

  void PresentPending() {
    present_scheduled_ = false;
    if (active_ && active_ == frame_.session) {
      if (tray_) tray_->UpdateMode(frame_.ascii);
      const auto session = sessions_.find(active_);
      const auto target = session == sessions_.end() ? nullptr : session->second.notify_window;
      if (has_caret_ && frame_.composing)
        popup_.Submit(frame_, target, caret_, placement_flags_, frame_changed_);
      else
        popup_.Submit({}, nullptr, {}, 0, false);
      frame_changed_ = false;
      if (mode_tip_anchor_) {
        ShowModeTip(frame_.ascii, *mode_tip_anchor_, mode_tip_centered_);
        mode_tip_anchor_.reset();
      } else if (mode_follow_) {
        if (mode_ui_.IsCountingDown()) FollowCaret(*mode_follow_);
        mode_follow_.reset();
      }
    }
  }

  void SweepSessions(HWND notify = nullptr, DWORD process = 0) {
    const auto now = GetTickCount64();
    for (auto it = sessions_.begin(); it != sessions_.end();) {
      const auto& session = it->second;
      DWORD owner = 0;
      if (session.notify_window) GetWindowThreadProcessId(session.notify_window, &owner);
      const bool abandoned = session.notify_window && owner != session.process;
      const bool replaced = notify && session.notify_window == notify && session.process == process;
      const bool idle = it->first != active_ && now - session.last_activity >= kSessionIdleTime;
      if (abandoned || replaced || idle) it = RemoveSession(it);
      else ++it;
    }
  }

 private:
  using Sessions = std::map<uint64_t, Session>;

  Sessions::iterator RemoveSession(Sessions::iterator it) {
    if (it->first == active_) Blur();
    // Keep shared dictionaries resident across the last editor closing.
    // Never reuse a session that has seen input or per-application options.
    if (sessions_.size() == 1 && !prepared_session_)
      prepared_session_ = CreateRimeSession();
    api_->destroy_session(it->second.rime);
    const auto next = sessions_.erase(it);
    if (sessions_.empty()) KillTimer(window_, kSweepSessions);
    return next;
  }

  State Open(const Request& request, DWORD process) {
    const auto notify = ClientWindow(request.args[0], request.args[1]);
    if (notify && !IsOwnedClientWindow(notify, process)) return {};
    SweepSessions(notify, process);
    if (sessions_.size() >= 512) return {};
    uint64_t token = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&token), sizeof(token), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 ||
        !token || sessions_.count(token)) return {};
    auto id = std::exchange(prepared_session_, RimeSessionId{});
    if (!id) id = CreateRimeSession();
    if (!id) return {};
    api_->set_option(id, "ascii_mode", global_ascii_ && ascii_);
    api_->set_option(id, "_inline_preedit", style_.inline_preedit);
    if (sessions_.empty()) SetTimer(window_, kSweepSessions, kSessionSweepInterval, nullptr);
    sessions_.emplace(token, Session{id, process, notify, GetTickCount64()});
    if (!next_menu_revision_) next_menu_revision_ = static_cast<uint32_t>(token);
    return Snapshot(token, true);
  }

  RimeSessionId CreateRimeSession() const {
    const auto id = api_->create_session();
    if (!id) return {};
    char schema[128]{};
    const bool already_selected = api_->get_current_schema(id, schema, sizeof(schema) - 1) &&
        std::string_view(schema) == kSchema;
    if (!already_selected && !api_->select_schema(id, kSchema)) {
      api_->destroy_session(id);
      return {};
    }
    return id;
  }

  std::string Property(RimeSessionId session, const char* name) {
    char buffer[4096];
    if (!api_->get_property(session, name, buffer, sizeof(buffer) - 1)) return {};
    buffer[sizeof(buffer) - 1] = '\0';
    return buffer;
  }

  bool Select(RimeSessionId session, int index) {
    if (Property(session, "weasel_keypad_prefix").empty() &&
        Property(session, "weasel_keypad_suffix").empty())
      return api_->select_candidate_on_current_page(session, index) != 0;
    RIME_STRUCT(RimeContext, context);
    if (!api_->get_context(session, &context)) return false;
    const bool visible = index < context.menu.num_candidates;
    api_->free_context(&context);
    if (!visible) return false;
    api_->highlight_candidate_on_current_page(session, index);
    return api_->process_key(session, XK_space, 0) != 0;
  }

  static std::map<std::string, std::wstring> CorrectionHints(const std::string& paths) {
    std::map<std::string, std::wstring> hints;
    std::istringstream lines(paths);
    for (std::string line; std::getline(lines, line);) {
      std::istringstream fields(line);
      std::string word, cost, edits, visible;
      if (!std::getline(fields, word, '\t') || !std::getline(fields, cost, '\t') ||
          !std::getline(fields, edits, '\t') || !std::getline(fields, visible)) continue;
      auto& hint = hints[word];
      if (visible == "1") {
        std::istringstream changes(edits);
        std::string edit;
        while (changes >> edit) {
          hint += hint.empty() ? L"纠错  " : L"  ";
          hint += Wide(edit);
        }
      }
    }
    return hints;
  }

  State Snapshot(uint64_t token, bool handled) {
    const auto id = sessions_.at(token).rime;
    State state;
    state.session = token;
    state.handled = handled;
    state.ascii = api_->get_option(id, "ascii_mode") != 0;
    state.inline_preedit = style_.inline_preedit;
    state.has_caret = active_ == token && has_caret_;
    RIME_STRUCT(RimeCommit, commit);
    if (api_->get_commit(id, &commit)) {
      state.commit = Wide(commit.text);
      api_->free_commit(&commit);
      if (!state.commit.empty()) RestoreRelearned(id);
      if (record_stats_ && !state.commit.empty()) {
        SYSTEMTIME date{};
        GetLocalTime(&date);
        char day[16]{};
        std::snprintf(day, sizeof(day), "%04u-%02u-%02u", static_cast<unsigned>(date.wYear),
                      static_cast<unsigned>(date.wMonth), static_cast<unsigned>(date.wDay));
        const auto count = std::count_if(state.commit.begin(), state.commit.end(),
            [](wchar_t ch) { return !IS_LOW_SURROGATE(ch); });
        typing_log_.Add(day, count);
      }
    }
    RIME_STRUCT(RimeContext, context);
    if (!api_->get_context(id, &context)) return state;
    const std::string_view preedit = context.composition.preedit ? context.composition.preedit : "";
    const auto prefix = Property(id, "weasel_keypad_prefix");
    const auto suffix = Property(id, "weasel_keypad_suffix");
    const auto prefix_cursor = Property(id, "weasel_keypad_prefix_cursor");
    state.preedit = Wide(std::string_view(prefix));
    const auto prefix_size = state.preedit.size();
    const auto body = Wide(preedit);
    state.preedit += body;
    const auto suffix_cursor = suffix.empty() || !prefix_cursor.empty()
        ? std::string() : Property(id, "weasel_keypad_cursor");
    if (!prefix_cursor.empty()) {
      state.caret = static_cast<uint32_t>(Wide(std::string_view(prefix).substr(0, std::strtoul(prefix_cursor.c_str(), nullptr, 10))).size());
    } else if (!suffix.empty() && suffix_cursor != "-1") {
      const auto position = std::strtoul(suffix_cursor.c_str(), nullptr, 10);
      state.caret = static_cast<uint32_t>(state.preedit.size() + Wide(std::string_view(suffix).substr(0, position)).size());
    } else {
      const auto position = static_cast<size_t>(context.composition.cursor_pos);
      const auto body_caret = position >= preedit.size() ? body.size() : Wide(preedit.substr(0, position)).size();
      state.caret = static_cast<uint32_t>(prefix_size + body_caret);
    }
    state.preedit += Wide(std::string_view(suffix));
    state.composing = !state.preedit.empty() || context.menu.num_candidates > 0;
    if (state.composing && prefix.empty() && suffix.empty() && state.commit.empty())
      state.snapshot = Wide(Property(id, "hanlin_snapshot"));
    auto& session = sessions_.at(token);
    const auto correction_paths = Property(id, "hanlin_paths");
    if (correction_paths != session.correction_paths) {
      session.correction_paths = correction_paths;
      session.correction_hints = CorrectionHints(correction_paths);
    }
    const auto& corrections = session.correction_hints;
    state.last_page = context.menu.is_last_page != 0;
    state.page = static_cast<uint32_t>(context.menu.page_no);
    state.selection = static_cast<uint32_t>(context.menu.highlighted_candidate_index);
    const auto count = (std::min)(static_cast<uint32_t>(context.menu.num_candidates), kMaxCandidates);
    const std::string_view keys = context.menu.select_keys ? context.menu.select_keys : "";
    state.candidates.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      const auto& candidate = context.menu.candidates[i];
      std::wstring label;
      if (context.select_labels && context.select_labels[i]) label = Wide(context.select_labels[i]);
      else if (i < keys.size()) label = Wide(keys.substr(i, 1));
      else label = std::to_wstring(i + 1);
      std::wstring comment = Wide(candidate.comment);
      if (!corrections.empty() && candidate.text) {
        const auto match = corrections.find(candidate.text);
        if (match != corrections.end()) {
          state.correction_mask |= uint64_t{1} << i;
          comment = match->second;
        }
      }
      state.candidates.push_back({Wide(candidate.text), std::move(comment), std::move(label)});
    }
    api_->free_context(&context);
    return state;
  }

  void Blur() {
    active_ = 0;
    has_caret_ = false;
    placement_flags_ = 0;
    mode_tip_anchor_.reset();
    mode_follow_.reset();
    popup_.Submit({}, nullptr, {}, 0, false);
    frame_ = {};
    mode_ui_.Hide();
  }

  void SetActive(uint64_t token) {
    if (active_ == token) return;
    Blur();
    active_ = token;
  }

  void SchedulePresent() {
    if (!present_scheduled_)
      present_scheduled_ = PostMessageW(window_, kPresent, 0, 0) != FALSE;
  }

 public:
  static void CALLBACK CaretLocationEvent(HWINEVENTHOOK, DWORD event, HWND source,
                                          LONG, LONG, DWORD, DWORD) {
    // Out-of-context hooks run on the installing thread. Keep nonstandard
    // caret object IDs, but only queue a single read of the latest position.
    auto host = active_host_;
    if (!host || !source) return;
    if (event == EVENT_SYSTEM_FOREGROUND) host->popup_.ForegroundChanged();
    if (host->caret_pending_ || !host->mode_ui_.IsCountingDown()) return;
    host->caret_pending_ = PostMessageW(host->window_, kCaretLocationChanged, 0, 0) != FALSE;
  }

  void UpdateModeTipFromSystemCaret() {
    caret_pending_ = false;
    if (!mode_ui_.IsCountingDown()) return;
    const auto foreground = GetForegroundWindow();
    const auto session = sessions_.find(active_);
    DWORD owner = 0;
    const auto thread = GetWindowThreadProcessId(foreground, &owner);
    if (!thread || session == sessions_.end()) return;
    if (owner != session->second.process) {
      GUITHREADINFO info{sizeof(info)};
      if (!GetGUIThreadInfo(thread, &info) ||
          !GetWindowThreadProcessId(info.hwndFocus, &owner) || owner != session->second.process) return;
    }
    RECT caret{};
    if (input_host::GetForegroundCaretRect(foreground, 20, caret))
      FollowCaret(caret);
  }

  void FollowCaret(const RECT& caret) {
    if (last_tip_ && last_tip_->x == caret.left && last_tip_->y == caret.bottom) return;
    last_tip_ = POINT{caret.left, caret.bottom};
    mode_ui_.UpdateInputPosition(caret, false);
  }

 private:

  State Place(const Request& request) {
    if (active_ != request.session) return {};
    const RECT caret{request.args[0], request.args[1], request.args[2], request.args[3]};
    const bool show_popup = (request.args[4] & kVisiblePlacement) && caret.bottom > caret.top;
    const int32_t flags = show_popup ? request.args[4] &
        (kCenterPlacement | kDetachedPlacement | kInlinePlacement) : 0;
    const bool changed = has_caret_ != show_popup || placement_flags_ != flags ||
        !EqualRect(&caret_, &caret);
    caret_ = caret;
    has_caret_ = show_popup;
    if (placement_flags_ != flags) frame_changed_ = true;
    placement_flags_ = flags;
    if (changed)
      SchedulePresent();
    State acknowledgement;
    acknowledgement.session = request.session;
    acknowledgement.handled = true;
    acknowledgement.has_caret = has_caret_;
    return acknowledgement;
  }

  void RenderPanel(const Request& request, State& reply) {
    if (active_ != request.session || frame_.session != active_ || !frame_.composing ||
        !frame_.menu_revision || frame_.menu_revision != static_cast<uint32_t>(request.args[1]) ||
        frame_.candidates.empty()) return;
    const LONG x = request.args[2], y = request.args[3];
    if (x == LONG_MAX || y == LONG_MAX) return;
    RECT caret{x, y, x + 1, y + 1};
    if (!input_host::RectTouchesMonitor(caret)) return;
    inline_ui_.InServer() = true;
    inline_ui_.style() = style_;
    weasel::Context context;
    // SSF artwork can include both strips on a single bitmap.
    FillCandidates(context, frame_, style_.ssf_enabled);
    inline_ui_.RenderPanel(context, caret, request.args[0],
        [&](const void* pixels, int width, int height, const std::vector<RECT>& cells,
            RECT previous, RECT next) {
      if (cells.empty() || cells.size() > kMaxCandidates || width <= 0 || height <= 0 ||
          static_cast<uint64_t>(width) * height > (kPanelLimit - sizeof(PanelHeader)) / 4) return;
      PanelHeader header{active_, frame_.menu_revision, static_cast<uint32_t>(cells.size()),
                         width, height, previous, next, {}};
      std::copy(cells.begin(), cells.end(), header.cells);
      const size_t bytes = static_cast<size_t>(width) * height * 4;
      reply.panel.resize(sizeof(header) + bytes);
      memcpy(reply.panel.data(), &header, sizeof(header));
      memcpy(reply.panel.data() + sizeof(header), pixels, bytes);
    });
  }

  void ShowModeTip(bool ascii, const RECT& anchor, bool centered) {
    if (!mode_ui_.panel_hwnd()) {
      mode_ui_.style() = style_;
      if (!mode_ui_.Create(nullptr)) return;
    }
    weasel::Status status;
    status.ascii_mode = ascii;
    status.show_mode_tip = true;
    mode_ui_.Update({}, status);
    last_tip_.reset();
    mode_ui_.UpdateInputPosition(anchor, centered);
    mode_ui_.ShowWithTimeout(kModeTipDuration);
  }

  void ReadStyle() {
    auto& style = style_;
    const auto preferences = personal_ / L"hanlin-ui.ini";
    style.hanlin_font_pixels = std::clamp(
        static_cast<int>(GetPrivateProfileIntW(L"UI", L"FontPixels", 16, preferences.c_str())), 12, 28);
    style.hanlin_animations = GetPrivateProfileIntW(L"UI", L"Animations", 1, preferences.c_str()) != 0;
    const auto color = [](BYTE r, BYTE g, BYTE b) {
      return static_cast<int>(0xff000000u | RGB(r, g, b));
    };
    style.font_face = style.label_font_face = style.comment_font_face = L"Arial,SimSun";
    // The native renderer takes points. At 96 DPI, 12 pt draws at 16 px.
    style.font_point = style.comment_font_point = style.label_font_point = 12;
    style.layout_type = weasel::UIStyle::LAYOUT_HORIZONTAL;
    style.label_text_format = L"%s.";
    style.margin_x = 10;
    style.margin_y = 8;
    style.spacing = 7;
    style.candidate_spacing = 16;
    style.hilite_spacing = 4;
    style.hilite_padding_x = 5;
    style.hilite_padding_y = 3;
    style.border = 1;
    style.round_corner = 5;
    style.round_corner_ex = 8;
    style.back_color = color(255, 252, 249);
    style.border_color = color(226, 223, 221);
    style.text_color = style.candidate_text_color = color(60, 60, 60);
    style.label_text_color = style.comment_text_color = color(115, 100, 96);
    style.hilited_back_color = style.hilited_candidate_back_color = color(252, 238, 235);
    style.hilited_text_color = style.hilited_candidate_text_color = color(147, 68, 77);
    style.hilited_label_text_color = style.hilited_comment_text_color = style.hilited_text_color;
    style.hover_type = weasel::UIStyle::HoverType::SEMI_HILITE;
    style.prevpage_color = style.nextpage_color = style.label_text_color;

    style.ssf_enabled = false;
    style.ssf_skin.clear();
    auto skin = personal_ / L"Skin";
    std::error_code error;
    if (!fs::is_regular_file(skin / L"skin.ini", error)) {
      const auto program_data = KnownDirectory(FOLDERID_ProgramData);
      skin = program_data.empty() ? fs::path{} : program_data / L"HanLin" / L"Skin";
    }
    if (!skin.empty() && fs::is_regular_file(skin / L"skin.ini", error)) {
      style.ssf_enabled = true;
      style.ssf_skin = skin.wstring();
    }

    RimeConfig config{};
    if (!api_->config_open("hanlin", &config) && !api_->config_open("weasel", &config)) return;
    Bool global_ascii = global_ascii_;
    if (api_->config_get_bool(&config, "global_ascii", &global_ascii))
      global_ascii_ = global_ascii != 0;
    api_->config_close(&config);
  }

  fs::path personal_;
  fs::path install_directory_;
  std::wstring shared_directory_;
  bool show_tray_ = false;
  HMODULE module_ = nullptr;
  RimeApi* api_ = nullptr;
  bool setup_ = false;
  bool initialized_ = false;
  HWND window_ = nullptr;
  std::unique_ptr<TrayIcon> tray_;
  weasel::UIStyle style_;
  PopupRenderer popup_;
  weasel::UI mode_ui_;
  weasel::UI inline_ui_;
  Sessions sessions_;
  CandidateRulesRevision rules_;
  std::set<std::string> pending_restores_;
  RimeSessionId prepared_session_ = 0;
  State frame_;
  uint64_t active_ = 0;
  uint32_t next_menu_revision_ = 0;
  RECT caret_{};
  bool has_caret_ = false;
  int32_t placement_flags_ = 0;
  std::optional<RECT> mode_tip_anchor_, mode_follow_;
  bool mode_tip_centered_ = true;
  bool record_stats_ = false;
  TypingLog typing_log_;
  bool frame_changed_ = false;
  bool present_scheduled_ = false;
  bool global_ascii_ = false;
  bool ascii_ = false;
  HWINEVENTHOOK caret_hooks_[3]{};
  bool caret_pending_ = false;
  std::optional<POINT> last_tip_;
  inline static thread_local EngineHost* active_host_ = nullptr;
};

LRESULT CALLBACK HostWindow(HWND window, UINT message, WPARAM word, LPARAM data) {
  const auto engine = reinterpret_cast<EngineHost*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_DESTROY) {
    if (engine) engine->CloseTray();
    PostQuitMessage(0);
    return 0;
  }
  if (engine && engine->HandleTrayMessage(message, word, data)) return 0;
  if (message == kPauseForSync) return engine && engine->PauseForSync();
  if (message == kCaretLocationChanged) {
    if (engine) engine->UpdateModeTipFromSystemCaret();
    return 0;
  }
  if (message == kReloadUiPreferences) {
    if (engine) engine->ReloadUiPreferences();
    return 0;
  }
  if (message == WM_TIMER && word == kCheckAutoSync) {
    if (engine) engine->CheckAutoSync();
    return 0;
  }
  if (message == kPresent || (message == WM_TIMER && word == kSweepSessions)) {
    if (engine) {
      if (message == kPresent) engine->PresentPending();
      else engine->SweepSessions();
    }
    return 0;
  }
  return DefWindowProcW(window, message, word, data);
}

int RunWindow(HINSTANCE image, EngineHost& engine, const fs::path& directory,
              const std::wstring& shared, const std::wstring& personal, bool enable_tray) {
  WNDCLASSW window_class{};
  window_class.lpfnWndProc = HostWindow;
  window_class.hInstance = image;
  window_class.lpszClassName = kHostWindowClass;
  RegisterClassW(&window_class);
  const auto window = CreateWindowExW(WS_EX_TOOLWINDOW, kHostWindowClass, kName, WS_POPUP,
                                     0, 0, 0, 0, nullptr, nullptr, image, nullptr);
  if (!window) return 1;
  SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&engine));
  engine.AttachWindow(window, image, directory, shared, personal, enable_tray);
  const auto result = RunTransport([&](const Request& request, DWORD process, State& reply) -> State& {
    return engine.Dispatch(request, process, reply);
  });
  if (IsWindow(window)) DestroyWindow(window);
  return result;
}

bool RefreshGeneratedCache(EngineHost& engine, const std::wstring& shared,
                           const std::wstring& personal, const std::string& revision,
                           const fs::path& build, const fs::path& previous, bool deploy) {
  const fs::path staging = fs::path(personal) / L".hanlin-build-staging";
  std::error_code error;
  if (!RemoveGeneratedCache(previous) || !RemoveGeneratedCache(staging) ||
      !fs::create_directory(staging, error)) return false;

  engine.Initialize(shared, personal, true, staging);
  const bool compiled = engine.Deploy(deploy);
  engine.Finalize();
  if (!compiled) {
    RemoveGeneratedCache(staging);
    return false;
  }

  std::ofstream stamp(staging / kDataRevision, std::ios::binary);
  stamp << revision;
  stamp.close();
  if (!stamp) return false;

  // Keep the previous cache until the new directory has taken its place.
  const auto attributes = GetFileAttributesW(build.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES) {
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
      return false;
    fs::rename(build, previous, error);
    if (error) return false;
  } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
    return false;
  }
  fs::rename(staging, build, error);
  if (error) return false;
  RemoveGeneratedCache(previous);
  return true;
}

bool MigrateLocalLearning(EngineHost& engine, const fs::path& shared, const fs::path& profile) {
  const auto marker = profile / L".hanlin-wanxiang-migrated";
  const auto old = profile / L"rime_ice.userdb";
  std::error_code error;
  if (fs::exists(marker, error) || error || !fs::exists(old, error)) return !error;
  if (!fs::is_directory(old, error) || error) return false;
  const auto archived = profile / L".hanlin-wanxiang-legacy";
  fs::create_directories(archived, error);
  if (error) return false;
  const WanxiangLexicon lexicon(shared / L"dicts" / L"zi.dict.yaml");
  const auto source = engine.ExportUserDict("rime_ice");
  const auto converted = archived / L"wanxiang-from-rime-ice.userdb.txt";
  if (source.empty() || !lexicon.Convert(source, converted)) return false;

  // A pre-release profile may already have a renamed LevelDB whose internal
  // database name is still rime_ice. Export it and preserve the original before
  // letting Rime recreate that database under the correct metadata.
  const auto current = profile / L"wanxiang.userdb";
  const auto parked = archived / current.filename();
  const auto recovered = archived / L"wanxiang-from-preview.userdb.txt";
  if (!fs::exists(parked, error) && !error && fs::exists(current, error)) {
    const auto preview = engine.ExportUserDict(kSchema);
    if (preview.empty() || !lexicon.Convert(preview, recovered)) return false;
    fs::rename(current, parked, error);
  }
  if (error || !engine.RestoreUserDict(converted)) return false;
  if (fs::exists(recovered, error) && !engine.RestoreUserDict(recovered)) return false;
  if (error || engine.ExportUserDict(kSchema).empty() || !engine.MigrateSettings()) return false;
  std::ofstream done(marker, std::ios::binary);
  done << kSchema << '\n';
  done.close();
  return static_cast<bool>(done);
}

// A new profile starts with exactly the presets used to compile the shipped
// dictionaries. An existing override or interrupted update requires deployment.
bool CanUsePackagedCache(const fs::path& shared, const fs::path& profile) {
  std::error_code error;
  auto entry = fs::directory_iterator(profile, error);
  for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
    const auto name = entry->path().filename();
    if (name != L".hanlin-sync-operation.lock" && name != L".hanlin-librime.lock")
      return false;
  }
  if (error) return false;
  for (const auto name : {L"wanxiang.custom.yaml", L"default.custom.yaml",
                          L"hanlin.custom.yaml", L"custom_phrase.txt"}) {
    if (!fs::is_regular_file(shared / L"preset" / name, error)) return false;
  }
  for (const auto name : {L"default.yaml", L"hanlin.yaml", L"wanxiang.schema.yaml",
                          L"wanxiang.table.bin", L"wanxiang.prism.bin", L"wanxiang.correction.bin",
                          L"wanxiang_reverse.schema.yaml", L"wanxiang_reverse.prism.bin",
                          L"wanxiang_reverse.table.bin", L"wanxiang_reverse.reverse.bin"}) {
    if (!fs::file_size(shared / L"build" / name, error) || error) return false;
  }
  return true;
}

int RunEngine(HINSTANCE image, const fs::path& directory, const std::wstring& shared,
              const std::wstring& personal, bool deploy, bool enable_tray) {
  const auto revision = ReadDataRevision(fs::path(shared) / kDataRevision);
  const bool packaged = !deploy && !revision.empty() && CanUsePackagedCache(shared, personal);
  if (!PrepareUserData(shared, personal, deploy)) return 1;
  const fs::path build = fs::path(personal) / L"build";
  const fs::path previous = fs::path(personal) / L".hanlin-build-previous";
  if (!RecoverGeneratedCache(build, previous)) return 1;

  EngineHost engine;
  if (!engine.Load(directory / L"rime.dll")) return 1;
  std::error_code error;
  const auto profile = fs::path(personal);
  const bool migration = fs::exists(profile / L"rime_ice.userdb", error) &&
      !fs::exists(profile / L".hanlin-wanxiang-migrated", error);
  if (error) return 1;
  const bool refresh = !revision.empty() &&
      (!fs::is_directory(build, error) ||
       ReadDataRevision(build / kDataRevision) != revision);
  if (migration) {
    engine.Initialize(shared, personal, true);
    const bool migrated = engine.UpdateInstallation() && MigrateLocalLearning(engine, shared, profile);
    engine.Finalize();
    if (!migrated) return 1;
  }
  if (deploy || (refresh && !packaged) || migration) {
    const bool updated = RefreshGeneratedCache(engine, shared, personal, revision, build, previous, deploy);
    if (!updated) {
      OutputDebugStringW(L"HanLin could not refresh the compiled Rime cache.\n");
      if (!RecoverGeneratedCache(build, previous) || migration) return 1;
    }
    if (deploy) return updated ? 0 : 1;
  }

  if (packaged) fs::create_directories(build, error);
  engine.Initialize(shared, personal, false);
  if (!engine.HasSchema() || !engine.PrepareFirstSession()) return 1;
  if (packaged && !error) {
    std::ofstream stamp(build / kDataRevision, std::ios::binary);
    stamp << revision;
  }
  return RunWindow(image, engine, directory, shared, personal, enable_tray);
}

std::string ReadInstallationId(const fs::path& personal) {
  std::ifstream file(personal / L"installation.yaml", std::ios::binary);
  if (!file) return {};
  constexpr std::string_view key = "installation_id:";
  std::string line;
  while (std::getline(file, line)) {
    if (line.rfind(key, 0) != 0) continue;
    std::string value = line.substr(key.size());
    const auto first = value.find_first_not_of(" \t\r\"'");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\"'");
    return value.substr(first, last - first + 1);
  }
  return {};
}

std::string JsonEscape(std::string_view text) {
  std::string escaped;
  escaped.reserve(text.size() + 8);
  for (const char ch : text) {
    switch (ch) {
      case '\\': escaped += "\\\\"; break;
      case '"': escaped += "\\\""; break;
      case '\n': escaped += "\\n"; break;
      case '\r': escaped += "\\r"; break;
      case '\t': escaped += "\\t"; break;
      default:
        if (static_cast<unsigned char>(ch) >= 0x20) escaped += ch;
    }
  }
  return escaped;
}

struct SyncFileInfo {
  std::wstring name;
  uintmax_t bytes = 0;
};

bool CollectSyncFiles(const fs::path& personal, const std::string& id,
                      std::vector<SyncFileInfo>& files, fs::path& root) {
  std::error_code error;
  root = personal / L"sync" / fs::path(Wide(id));
  if (id.empty() || !fs::is_directory(root, error)) {
    // A profile without a readable installation id still reports what librime
    // exported, using the newest directory under sync/.
    root.clear();
    const fs::path parent = personal / L"sync";
    if (!fs::is_directory(parent, error)) return false;
    std::filesystem::file_time_type newest{};
    for (const auto& entry : fs::directory_iterator(parent, error)) {
      if (error) break;
      std::error_code kind;
      if (!entry.is_directory(kind)) continue;
      std::error_code stamp_error;
      const auto stamp = entry.last_write_time(stamp_error);
      if (stamp_error) continue;
      if (root.empty() || stamp > newest) {
        root = entry.path();
        newest = stamp;
      }
    }
    if (root.empty()) return false;
  }
  for (const auto& entry : fs::directory_iterator(root, error)) {
    if (error) break;
    std::error_code kind;
    if (!entry.is_regular_file(kind)) continue;
    const auto name = entry.path().filename().wstring();
    if (name != L"wanxiang.userdb.txt") continue;
    files.push_back({name, entry.file_size(kind)});
  }
  return !files.empty();
}

bool MergeLearningSnapshots(EngineHost& engine, const fs::path& shared, const fs::path& profile,
                            const std::string& installation_id) {
  std::error_code error;
  const fs::path root = profile / L"sync";
  if (!fs::exists(root, error)) return !error;
  const auto owner = fs::path(Wide(installation_id));
  std::optional<WanxiangLexicon> lexicon;
  const auto converted = profile / L".hanlin-wanxiang-sync.userdb.txt";
  auto entry = fs::directory_iterator(root, error);
  for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
    if (entry->path().filename() == owner || !entry->is_directory(error)) continue;
    const auto wanxiang = entry->path() / L"wanxiang.userdb.txt";
    const auto legacy = entry->path() / L"rime_ice.userdb.txt";
    if (fs::exists(wanxiang, error)) {
      if (!engine.RestoreUserDict(wanxiang)) return false;
    } else if (!error && fs::exists(legacy, error)) {
      if (!lexicon) lexicon.emplace(shared / L"dicts" / L"zi.dict.yaml");
      const bool merged = lexicon->Convert(legacy, converted) && engine.RestoreUserDict(converted);
      std::error_code ignored;
      fs::remove(converted, ignored);
      if (!merged) return false;
    }
    if (error) return false;
  }
  return !error;
}

// Standalone user data sync: the profile is supplied explicitly, the desktop host
// mutex is never taken, no window or tray is created and the TSF service is untouched.
// The outcome is written to <profile>\sync-report.json because a windows-subsystem
// binary has no stdout for the packaging scripts to read.
int RunSyncUserData(const fs::path& directory, const std::wstring& shared,
                    const fs::path& personal) {
  const auto engine_guard = CreateFileW((personal / L".hanlin-librime.lock").c_str(),
      GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (engine_guard == INVALID_HANDLE_VALUE) return 3;
  const fs::path report_path = personal / L"sync-report.json";
  std::ofstream report(report_path, std::ios::binary | std::ios::trunc);
  if (!report) { CloseHandle(engine_guard); return 1; }

  EngineHost engine;
  std::string error;
  bool synced = false;
  std::string installation_id;
  std::vector<SyncFileInfo> files;
  fs::path sync_root;
  if (!engine.Load(directory / L"rime.dll")) {
    error = "could not load rime.dll";
  } else {
    // The deployment module group (core, dict, levers) registers the sync tasks;
    // the regular service initialization only loads core, dict and gears.
    engine.Initialize(shared, personal.wstring(), true);
    const bool installed = engine.UpdateInstallation();
    installation_id = ReadInstallationId(personal);
    const bool ready = installed && !installation_id.empty() &&
        MigrateLocalLearning(engine, shared, personal) &&
        MergeLearningSnapshots(engine, shared, personal, installation_id);
    std::error_code inspect;
    const bool has_db = fs::is_directory(personal / L"wanxiang.userdb", inspect);
    synced = ready && (!has_db || !engine.ExportUserDict(kSchema).empty());
    const bool exported =
        synced && CollectSyncFiles(personal, installation_id, files, sync_root);
    engine.Finalize();
    if (!ready)
      error = "librime could not restore the first user dictionary";
    else if (!synced)
      error = "librime rejected the user data sync";
    else if (!exported)
      error = "librime exported no *.userdb.txt";
    synced = exported;
  }

  uintmax_t total = 0;
  for (const auto& file : files) total += file.bytes;

  report << "{\n";
  report << "  \"ok\": " << (synced ? "true" : "false") << ",\n";
  report << "  \"profile\": \"" << JsonEscape(Utf8(personal.wstring())) << "\",\n";
  report << "  \"sharedData\": \"" << JsonEscape(Utf8(shared)) << "\",\n";
  report << "  \"installationId\": \"" << JsonEscape(installation_id) << "\",\n";
  report << "  \"syncDir\": \"" << JsonEscape(Utf8(sync_root.wstring())) << "\",\n";
  report << "  \"totalBytes\": " << total << ",\n";
  report << "  \"files\": [";
  for (size_t index = 0; index < files.size(); ++index) {
    report << (index ? ",\n" : "\n") << "    {\"name\": \""
           << JsonEscape(Utf8(files[index].name)) << "\", \"bytes\": "
           << files[index].bytes << "}";
  }
  report << (files.empty() ? "]" : "\n  ]") << ",\n";
  report << "  \"error\": \"" << JsonEscape(error) << "\"\n";
  report << "}\n";
  report.close();
  CloseHandle(engine_guard);
  return synced ? 0 : 1;
}

int RunHost(HINSTANCE image) {
  wchar_t filename[32768]{};
  const DWORD length = GetModuleFileNameW(image, filename, static_cast<DWORD>(std::size(filename)));
  if (!length || length >= std::size(filename)) return 1;
  const auto directory = std::filesystem::path(filename).parent_path();
  const auto runtime_data = directory / L"RuntimeData";
  std::error_code runtime_error;
  auto shared = (fs::is_regular_file(runtime_data / L"default.yaml", runtime_error)
      ? runtime_data : directory / L"data").wstring();
  std::wstring personal;
  std::wstring sync_user, sync_deploy;

  int count = 0;
  const auto args = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!args) return 1;
  if (count == 2 && std::wstring_view(args[1]) == L"--enable-profile") {
    LocalFree(args);
    return EnableUserProfile();
  }
  if (count == 2 && std::wstring_view(args[1]) == L"--health") {
    LocalFree(args);
    State state;
    return Client().Call({kProtocolVersion, Command::Health, 0, {}}, state) && state.handled ? 0 : 1;
  }
  if (count == 4 && std::wstring_view(args[1]) == L"--preview-pinyin") {
    const fs::path profile(args[2]), resources(args[3]);
    LocalFree(args);
    if (!profile.is_absolute() || !resources.is_absolute() ||
        !fs::is_regular_file(profile / L"pinyin.txt", runtime_error) ||
        !fs::is_regular_file(resources / L"build" / L"wanxiang.schema.yaml", runtime_error))
      return 2;
    EngineHost engine;
    if (!engine.Load(directory / L"rime.dll")) return 1;
    engine.Initialize(resources.wstring(), profile.wstring(), false);
    return engine.PreviewPinyin(profile);
  }
  if (count == 3 && std::wstring_view(args[1]) == L"--compile-package-data") {
    const fs::path profile(args[2]);
    LocalFree(args);
    // Package compilation has its own empty profile and never enters the desktop host or its mutex.
    std::error_code error;
    if (!profile.is_absolute() || !fs::is_directory(shared, error) ||
        !fs::create_directory(profile, error))
      return 2;
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto result = RunEngine(image, directory, shared, profile.wstring(), true, false);
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
  }
  bool stop = false, idle_stop = false;
  bool deploy = false;
  bool desktop_update = false;
  bool enable_tray = false;
  bool valid = true;
  for (int i = 1; i < count; ++i) {
    const std::wstring_view key(args[i]);
    if (key == L"--stop") stop = true;
    else if (key == L"--stop-idle") idle_stop = true;
    else if (key == L"--deploy") deploy = true;
    else if (key == L"--activate-desktop-update") desktop_update = true;
    else if (key == L"--no-tray") enable_tray = false;
    else if (key == L"--show-tray") enable_tray = true;
    else if (key == L"--shared-data" && i + 1 < count) shared = args[++i];
    else if (key == L"--user-data" && i + 1 < count) personal = args[++i];
    else if (key == L"--sync-user-data" && i + 1 < count) sync_user = args[++i];
    else if (key == L"--deploy-sync-profile" && i + 1 < count) sync_deploy = args[++i];
    else valid = false;
  }
  LocalFree(args);
  if (!valid || (stop && deploy) || (desktop_update && (stop || deploy))) return 2;
  if (stop) return StopRunningHost();
  if (idle_stop) return StopRunningHost(true);
  if (!sync_deploy.empty()) {
    // The sync script holds the profile operation lock, and the live host has released this profile.
    const fs::path profile(sync_deploy);
    std::error_code error;
    if (!profile.is_absolute() || !fs::is_directory(profile, error) ||
        !fs::is_directory(shared, error)) return 2;
    const auto guard = CreateFileW((profile / L".hanlin-librime.lock").c_str(),
        GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (guard == INVALID_HANDLE_VALUE) return 3;
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto result = RunEngine(image, directory, shared, sync_deploy, true, false);
    if (SUCCEEDED(initialized)) CoUninitialize();
    CloseHandle(guard);
    return result;
  }
  if (!sync_user.empty()) {
    // One-shot user dictionary sync: explicit profile, no desktop host involvement.
    const fs::path profile(sync_user);
    std::error_code error;
    if (!profile.is_absolute() || !fs::is_directory(profile, error) ||
        !fs::is_directory(shared, error))
      return 2;
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto result = RunSyncUserData(directory, shared, profile);
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
  }

  if (personal.empty()) personal = DefaultUserDataDirectory();
  std::error_code error;
  if (personal.empty() || !std::filesystem::is_directory(shared, error)) return 1;

  const auto sid = UserSid();
  const auto name = L"Local\\HanLinEngineHost." + sid;
  const HANDLE mutex = CreateMutexW(nullptr, FALSE, name.c_str());
  if (!mutex) return 1;
  const bool already_running = GetLastError() == ERROR_ALREADY_EXISTS;
  if (desktop_update) {
    const auto event_name = L"Local\\HanLinDesktopUpdate." + sid;
    const auto ready = OpenEventW(SYNCHRONIZE, FALSE, event_name.c_str());
    const bool reserved = ready && WaitForSingleObject(ready, 0) == WAIT_OBJECT_0;
    if (ready) CloseHandle(ready);
    if (!already_running || !reserved) { CloseHandle(mutex); return 2; }
  } else if (already_running) {
    CloseHandle(mutex);
    return deploy ? 3 : 0;
  }
  fs::create_directories(personal, error);
  const auto profile_guard = CreateFileW((fs::path(personal) / L".hanlin-sync-operation.lock").c_str(),
      GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
      OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (profile_guard == INVALID_HANDLE_VALUE) {
    CloseHandle(mutex);
    return 3;
  }
  const auto engine_guard = CreateFileW((fs::path(personal) / L".hanlin-librime.lock").c_str(),
      GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (engine_guard == INVALID_HANDLE_VALUE) {
    CloseHandle(profile_guard);
    CloseHandle(mutex);
    return 3;
  }
  const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const auto result = RunEngine(image, directory, shared, personal, deploy, enable_tray);
  CloseHandle(engine_guard);
  CloseHandle(profile_guard);
  if (SUCCEEDED(initialized)) CoUninitialize();
  CloseHandle(mutex);
  return result;
}

}  // namespace
}  // namespace hanlin

int WINAPI wWinMain(HINSTANCE image, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  return hanlin::RunHost(image);
}
