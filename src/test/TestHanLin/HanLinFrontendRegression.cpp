#include "TsfObjects.h"

#include <textstor.h>

#include <algorithm>
#include <cstdio>
#include <chrono>
#include <initializer_list>
#include <string_view>

using hanlin::ComPtr;

class Store final : public ITextStoreACP, public ITfContextOwnerCompositionSink {
 public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITextStoreACP) *out = static_cast<ITextStoreACP*>(this);
    else if (id == IID_ITfContextOwnerCompositionSink) *out = static_cast<ITfContextOwnerCompositionSink*>(this);
    else return E_NOINTERFACE;
    AddRef(); return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    auto remaining = --refs_;
    if (!remaining) delete this;
    return remaining;
  }
  HRESULT STDMETHODCALLTYPE AdviseSink(REFIID, IUnknown* sink, DWORD) override { return sink->QueryInterface(IID_PPV_ARGS(&sink_)); }
  HRESULT STDMETHODCALLTYPE UnadviseSink(IUnknown*) override { sink_.Reset(); return S_OK; }
  HRESULT STDMETHODCALLTYPE RequestLock(DWORD lock, HRESULT* result) override {
    if ((reject_write_lock || reject_next_write) && (lock & TS_LF_READWRITE) == TS_LF_READWRITE) {
      reject_next_write = false;
      *result = TS_E_SYNCHRONOUS;
      return S_OK;
    }
    if (lock_) {
      if (lock & TS_LF_SYNC) { *result = TS_E_SYNCHRONOUS; return S_OK; }
      pending_ = lock;
      *result = TS_S_ASYNC;
      return S_OK;
    }
    if (!sink_) return E_UNEXPECTED;
    lock_ = lock;
    *result = sink_->OnLockGranted(lock);
    while (pending_) {
      lock_ = pending_;
      pending_ = 0;
      sink_->OnLockGranted(lock_);
    }
    lock_ = 0;
    if (!deferred_text.empty()) {
      text.insert(deferred_start, deferred_text);
      selected_.acpStart = selected_.acpEnd = deferred_start + static_cast<LONG>(deferred_text.size());
      deferred_text.clear();
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetStatus(TS_STATUS* status) override {
    *status = {};
    if (read_only_) status->dwDynamicFlags = TS_SD_READONLY;
    return S_OK;
  }
  void SetReadOnly(bool read_only) {
    read_only_ = read_only;
    if (sink_) sink_->OnStatusChange(TS_SD_READONLY);
  }
  void RefreshLastCharacter(wchar_t value) {
    text.back() = value;
    TS_TEXTCHANGE change{Count() - 1, Count(), Count()};
    sink_->OnTextChange(0, &change);
  }
  void SelectRange(LONG start, LONG end) {
    selected_ = {start, end, {TS_AE_END, FALSE}};
    sink_->OnSelectionChange();
  }
  HRESULT STDMETHODCALLTYPE QueryInsert(LONG start, LONG end, ULONG, LONG* at, LONG* until) override {
    if (start < 0 || end < start || end > Count()) return TS_E_INVALIDPOS;
    *at = start; *until = end; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetSelection(ULONG, ULONG count, TS_SELECTION_ACP* selection, ULONG* fetched) override {
    *fetched = count ? 1 : 0;
    if (count) *selection = selected_;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetSelection(ULONG count, const TS_SELECTION_ACP* selection) override {
    if (count != 1) return E_INVALIDARG;
    selected_ = *selection;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetText(LONG start, LONG end, WCHAR* output, ULONG capacity, ULONG* read,
                                    TS_RUNINFO* runs, ULONG max_runs, ULONG* written, LONG* next) override {
    if (end < 0) end = Count();
    if (start < 0 || end < start || end > Count()) return TS_E_INVALIDPOS;
    *read = (std::min)(capacity, static_cast<ULONG>(end - start));
    if (*read) text.copy(output, *read, start);
    *written = max_runs && end > start ? 1 : 0;
    if (*written) runs[0] = TS_RUNINFO{*read ? *read : static_cast<ULONG>(end - start), TS_RT_PLAIN};
    *next = capacity ? start + *read : end;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetText(DWORD, LONG start, LONG end, const wchar_t* input, ULONG length, TS_TEXTCHANGE* change) override {
    if (start < 0 || end < start || end > Count()) return TS_E_INVALIDPOS;
    ++writes;
    // A bridged editor accepted the insertion but its view is stale until unlock.
    if (defer_insert && start == end && length) {
      defer_insert = false;
      deferred_start = start;
      deferred_text.assign(input, length);
      return E_FAIL;
    }
    if (input && rejects_remaining && std::wstring_view(input, length) == L"你好") {
      --rejects_remaining;
      return E_FAIL;
    }
    text.replace(start, end - start, input ? input : L"", length);
    if (change) *change = {start, end, start + static_cast<LONG>(length)};
    selected_.acpStart = selected_.acpEnd = start + static_cast<LONG>(length);
    if (fail_after_write && length) {
      fail_after_write = false;
      return E_FAIL;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetFormattedText(LONG,LONG,IDataObject**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetEmbedded(LONG,REFGUID,REFIID,IUnknown**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE QueryInsertEmbedded(const GUID*,const FORMATETC*,BOOL* allowed) override { *allowed = FALSE; return S_OK; }
  HRESULT STDMETHODCALLTYPE InsertEmbedded(DWORD,LONG,LONG,IDataObject*,TS_TEXTCHANGE*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE InsertTextAtSelection(DWORD flags, const wchar_t* input, ULONG length,
                                                  LONG* start, LONG* end, TS_TEXTCHANGE* change) override {
    auto initial = selected_;
    auto result = S_OK;
    if (!(flags & TS_IAS_QUERYONLY)) result = SetText(0, initial.acpStart, initial.acpEnd, input, length, change);
    if (start) *start = initial.acpStart;
    if (end) *end = (flags & TS_IAS_QUERYONLY) ? initial.acpEnd : selected_.acpEnd;
    return result;
  }
  HRESULT STDMETHODCALLTYPE InsertEmbeddedAtSelection(DWORD,IDataObject*,LONG*,LONG*,TS_TEXTCHANGE*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE RequestSupportedAttrs(DWORD,ULONG,const TS_ATTRID*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE RequestAttrsAtPosition(LONG,ULONG,const TS_ATTRID*,DWORD) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE RequestAttrsTransitioningAtPosition(LONG,ULONG,const TS_ATTRID*,DWORD) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE FindNextAttrTransition(LONG,LONG halt,ULONG,const TS_ATTRID*,DWORD,LONG* next,BOOL* found,LONG* offset) override {
    *next = halt; *found = FALSE; *offset = 0; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE RetrieveRequestedAttrs(ULONG,TS_ATTRVAL*,ULONG* fetched) override { *fetched = 0; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetEndACP(LONG* end) override { *end = Count(); return S_OK; }
  HRESULT STDMETHODCALLTYPE GetActiveView(TsViewCookie* cookie) override { *cookie = 1; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetACPFromPoint(TsViewCookie,const POINT*,DWORD,LONG* pos) override { *pos = selected_.acpEnd; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie,LONG,LONG,RECT* rect,BOOL* clipped) override { *rect = test_caret; *clipped = FALSE; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie,RECT* rect) override { *rect = {0,0,1920,1080}; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetWnd(TsViewCookie,HWND* window) override { *window = view_window; return S_OK; }
  HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView*, BOOL* allow) override { *allow = TRUE; ++starts; return S_OK; }
  HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView*, ITfRange*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView*) override { ++ends; return S_OK; }

  std::wstring text;
  RECT test_caret{220,140,222,158};
  HWND view_window = nullptr;
  int starts = 0;
  int ends = 0;
  bool reject_write_lock = false;
  bool reject_next_write = false;
  int rejects_remaining = 0;
  bool fail_after_write = false;
  bool defer_insert = false;
  int writes = 0;

 private:
  LONG deferred_start = 0;
  std::wstring deferred_text;
  LONG Count() const { return static_cast<LONG>(text.size()); }
  ULONG refs_ = 1;
  DWORD lock_ = 0;
  DWORD pending_ = 0;
  bool read_only_ = false;
  TS_SELECTION_ACP selected_{0,0,{TS_AE_NONE,FALSE}};
  ComPtr<ITextStoreACPSink> sink_;
};

namespace {

// Keep native text-store locks and ranges, with direct delivery to the test TIP.
// TSF's system key sink registration requires an installed input profile.
class ThreadManager final : public ITfThreadMgr, public ITfKeystrokeMgr {
 public:
  explicit ThreadManager(ITfThreadMgr* native, bool draw_popup = false)
      : native_(native), draw_popup_(draw_popup) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (!out) return E_POINTER;
    if (draw_popup_ && id == IID_ITfUIElementMgr) { *out = nullptr; return E_NOINTERFACE; }
    if (id == IID_IUnknown || id == IID_ITfThreadMgr) *out = static_cast<ITfThreadMgr*>(this);
    else if (id == IID_ITfKeystrokeMgr) *out = static_cast<ITfKeystrokeMgr*>(this);
    else return native_->QueryInterface(id, out);
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto remaining = --refs_;
    if (!remaining) delete this;
    return remaining;
  }
  HRESULT STDMETHODCALLTYPE GetFocus(ITfDocumentMgr** focus) override { return native_->GetFocus(focus); }
  HRESULT STDMETHODCALLTYPE AdviseKeyEventSink(TfClientId, ITfKeyEventSink*, BOOL) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE UnadviseKeyEventSink(TfClientId) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE Activate(TfClientId*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Deactivate() override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE CreateDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SetFocus(ITfDocumentMgr*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE IsThreadFocus(BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetForeground(CLSID*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE TestKeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE TestKeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE KeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE KeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetPreservedKey(ITfContext*, const TF_PRESERVEDKEY*, GUID*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE IsPreservedKey(REFGUID, const TF_PRESERVEDKEY*, BOOL*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE PreserveKey(TfClientId, REFGUID, const TF_PRESERVEDKEY*, const WCHAR*, ULONG) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE UnpreserveKey(REFGUID, const TF_PRESERVEDKEY*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SetPreservedKeyDescription(REFGUID, const WCHAR*, ULONG) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetPreservedKeyDescription(REFGUID, BSTR*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SimulatePreservedKey(ITfContext*, REFGUID, BOOL*) override { return E_NOTIMPL; }

 private:
  ULONG refs_ = 1;
  ComPtr<ITfThreadMgr> native_;
  bool draw_popup_;
};

bool Check(bool passed, const char* test) {
  std::printf("%s %s\n", passed ? "PASS" : "FAIL", test);
  return passed;
}

bool CheckResult(HRESULT result, const char* operation) {
  if (SUCCEEDED(result)) return true;
  std::printf("%s HRESULT=0x%08lx\n", operation, static_cast<unsigned long>(result));
  return false;
}

// Use an isolated profile. Keep exact, transposed and inserted letters on
// the normal host/transport path, including the original input on Backspace.
bool TestPinyin() {
  using namespace hanlin;
  struct Example { const char* code; const wchar_t* text; bool corrected; };
  static constexpr Example cases[] = {
      {"qingbangwodakaizhegewenjian", L"请帮我打开这个文件", false},
      {"qingbangwodakkaizhegewenjian", L"请帮我打开这个文件", true},
      {"qignbnagmnagkiadegn", L"请帮忙开灯", true},
      {"wojintianxiangquchaoshimaidongxi", L"我今天想去超市买东西", false},
      {"wojintianxiangquchaoshimaidonggxi", L"我今天想去超市买东西", true},
      {"womenmigntianyiqiquchifan", L"我们明天一起去吃饭", true},
      {"jitnianwanshang", L"今天晚上", true},
      {"qingbangwodakaizhegewehjian", L"请帮我打开这个文件", true},
      {"qingbangwodakaizhegewxenjian", L"请帮我打开这个文件", true},
      {"mingtianxiawuqushngban", L"明天下午去上班", true},
      {"qingbangwodakaizhegewnjian", L"请帮我打开这个文件", true}
  };
  Client client;
  State state;
  if (!client.Call({}, state) || !state.session) return false;
  const auto session = state.session;
  auto key = [&](int symbol, int modifiers = 0) {
    return client.Call({kProtocolVersion, Command::Key, session, {symbol, modifiers}}, state) &&
        state.session == session && state.handled && state.commit.empty();
  };
  bool partial = true;
  for (std::string_view code : {"fangzh", "womenzh", "jintiansh", "nihaoch", "fangzhon", "wozaishangh"}) {
    bool ok = client.Call({kProtocolVersion, Command::Clear, session}, state);
    for (char ch : code) ok = ok && key(ch);
    ok = ok && !state.candidates.empty() && !state.correction_mask &&
         key(0xff08) && key(code.back()) && !state.correction_mask;
    if (!ok) std::printf("failed partial syllable: %.*s\n", static_cast<int>(code.size()), code.data());
    partial &= ok;
  }
  bool passed = true;
  for (auto& sample : cases) {
    std::wstring raw;
    bool ok = client.Call({kProtocolVersion, Command::Clear, session}, state);
    for (char ch : std::string_view(sample.code)) {
      raw += ch;
      ok = ok && key(ch) && state.snapshot == raw + L" " + std::to_wstring(raw.size());
    }
    auto expected = [&] {
      return !state.candidates.empty() && state.candidates.front().text == sample.text &&
             bool(state.correction_mask & 1) == sample.corrected;
    };
    ok = ok && expected() && key(0xff08, 2) &&
         state.snapshot == raw.substr(0, raw.size() - 1) + L" " + std::to_wstring(raw.size() - 1) &&
         key(raw.back()) && expected();
    if (!ok) std::printf("failed input: %s\n", sample.code);
    passed &= ok;
  }
  // Exercise both SSF menu actions through the same revision-checked
  // commands that the popup and the inline panel send.
  const auto raw = state.snapshot;
  const auto revision = state.menu_revision;
  auto preference = [&](int action, uint32_t menu) {
    return client.Call({kProtocolVersion, Command::CandidatePreference, session,
                        {action << 8, static_cast<int32_t>(menu)}}, state) &&
           state.session == session && state.commit.empty();
  };
  const bool remembered = passed && preference(7, revision) && state.handled &&
      state.snapshot == raw && (state.correction_mask & 1) && state.menu_revision != revision;
  const auto updated = state.menu_revision;
  const bool ignored = remembered && preference(6, revision) && !state.handled &&
      preference(6, updated) && state.handled && state.snapshot == raw && !state.correction_mask;
  client.Call({kProtocolVersion, Command::Close, session}, state);
  return Check(partial, "unfinished syllables do not trigger spelling corrections") &
      Check(passed, "sentence corrections preserve raw input, Caps Lock deletion and retyping") &
      Check(ignored, "remember and ignore corrections reject stale menus and preserve raw input");
}

// Opt-in because these commands change the isolated profile's preferences.
bool TestRelearning() {
  using namespace hanlin;
  Client client;
  State state;
  if (!client.Call({}, state) || !state.session) return false;
  auto session = state.session;
  const auto first_session = session;
  auto send = [&](Command command, int value = 0, uint32_t revision = 0) {
    return client.Call({kProtocolVersion, command, session,
                        {value, static_cast<int32_t>(revision)}}, state) &&
           state.session == session && state.handled;
  };
  auto type = [&](std::string_view code) {
    for (char symbol : code)
      if (!send(Command::Key, symbol) || !state.commit.empty()) return false;
    return !state.candidates.empty();
  };
  auto index = [&](std::wstring_view text) {
    for (size_t i = 0; i < state.candidates.size(); ++i)
      if (state.candidates[i].text == text) return static_cast<int>(i);
    return -1;
  };
  auto choose = [&](std::string_view code, std::wstring_view text) {
    if (!type(code)) return false;
    for (int page = 0; page < 5; ++page) {
      const int row = index(text);
      if (row >= 0)
        return send(Command::Select, row, state.menu_revision) && state.commit == text;
      if (state.last_page || !send(Command::Page, 0, state.menu_revision)) break;
    }
    return false;
  };
  auto preference = [&](int action) {
    const int row = index(L"你好");
    return row >= 0 && send(Command::CandidatePreference, (action << 8) | row,
                            state.menu_revision) && state.commit.empty();
  };
  auto check_word = [&](bool visible) {
    return type("nihao") && (index(L"你好") >= 0) == visible && send(Command::Clear);
  };
  auto assemble = [&] { return choose("ni", L"你") && choose("hao", L"好"); };
  const bool ok =
      Check(choose("nihao", L"你好") && type("nihao") && preference(1) &&
            preference(12) && index(L"你好") == 1, "weight and pin the target") &&
      Check(preference(3) && index(L"你好") < 0 && send(Command::Clear) &&
            check_word(false), "remove a non-first candidate and cancel spelling") &&
      Check(choose("ni", L"你") && send(Command::Blur) && send(Command::Focus) &&
            choose("hao", L"好") && check_word(false), "focus boundary breaks inferred words") &&
      Check(assemble() && check_word(false), "one observation keeps the candidate removed") &&
      Check(assemble() && check_word(true), "second observation restores the candidate") &&
      Check(type("nihao") && preference(3) && send(Command::Clear) &&
            assemble() && check_word(false), "remove again resets previous observations") &&
      Check(choose("ni'hao", L"你好") && check_word(true), "explicit selection restores immediately");
  // Prime two separate Rime contexts, then edit one while the other is idle.
  bool shared = ok && client.Call({}, state) && state.session && state.session != first_session;
  if (shared) {
    session = state.session;
    shared = type("nihao") && preference(19) && index(L"你好") < 0 &&
             send(Command::Page, 0, state.menu_revision) && index(L"你好") == 3 &&
             send(Command::Clear);
    client.Call({kProtocolVersion, Command::Close, session}, state);
    session = first_session;
    shared = shared && type("nihao") && index(L"你好") < 0 &&
             send(Command::Page, 0, state.menu_revision) && index(L"你好") == 3 &&
             preference(4) && send(Command::Clear) && check_word(true);
  }
  client.Call({kProtocolVersion, Command::Close, session}, state);
  return Check(shared, "page-two pin and reset propagate between sessions");
}

bool TestTransport() {
  using namespace hanlin;
  const auto module = GetModuleHandleW(nullptr);
  WNDCLASSW type{};
  type.hInstance = module;
  type.lpfnWndProc = DefWindowProcW;
  type.lpszClassName = kClientWindowClass;
  if (!RegisterClassW(&type)) return false;
  const auto window = CreateWindowW(kClientWindowClass, nullptr, 0, 0, 0, 0, 0,
                                    HWND_MESSAGE, nullptr, module, nullptr);
  if (!window) return false;
  Client client;
  State state;
  const auto handle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(window));
  Request open;
  open.args = {static_cast<int32_t>(handle), static_cast<int32_t>(handle >> 32)};
  bool initial = false;
  const auto deadline = GetTickCount64() + 5000;
  do {
    initial = client.Call(open, state) && state.session;
    if (!initial) Sleep(50);
  } while (!initial && GetTickCount64() < deadline);
  const auto old = state.session;
  const bool replaced = initial && client.Call(open, state) && state.session && state.session != old;
  const auto current = state.session;
  const bool recovered = replaced && client.Call({kProtocolVersion, Command::Focus, old}, state) && !state.session;

  bool translated = recovered;
  uint32_t old_menu = 0;
  for (char key : std::string_view("nihao")) {
    if (!translated) break;
    translated = client.Call({kProtocolVersion, Command::Key, current, {key}}, state) &&
        state.session == current && state.handled;
    if (!old_menu) old_menu = state.menu_revision;
  }
  const bool separated = state.preedit == L"ni'hao" && state.caret == 6;
  const auto visible_menu = state.menu_revision;
  const auto choices = state.candidates.size();
  const bool stale = translated && old_menu && visible_menu && visible_menu != old_menu &&
      client.Call({kProtocolVersion, Command::Select, current, {0, static_cast<int32_t>(old_menu)}}, state) &&
      state.session == current && !state.handled && state.commit.empty();
  const bool highlighted = choices < 2 ||
      (client.Call({kProtocolVersion, Command::Highlight, current, {1, static_cast<int32_t>(visible_menu)}}, state) &&
       state.handled && state.selection == 1 && state.menu_revision == visible_menu);
  const bool selected = stale && highlighted &&
      client.Call({kProtocolVersion, Command::Select, current, {0, static_cast<int32_t>(visible_menu)}}, state) &&
      state.handled && state.commit == L"你好";
  if (!selected) std::printf("menu translated=%d stale=%d highlight=%d selection=%d count=%zu\n",
                            translated, stale, highlighted, selected, choices);
  const std::array<int32_t, 6> position{200, 140, 201, 160, 1};
  const bool placement = selected &&
      client.Call({kProtocolVersion, Command::Place, current, position}, state) && state.has_caret &&
      client.Call({kProtocolVersion, Command::Place, current}, state) && state.session == current && !state.has_caret &&
      client.Call({kProtocolVersion, Command::Place, current, position}, state) && state.has_caret;
  const bool ascii = placement &&
      client.Call({kProtocolVersion, Command::SetAscii, current, {1}}, state) && state.ascii &&
      client.Call({kProtocolVersion, Command::Key, current, {'!'}}, state) &&
      state.ascii && !state.handled && !state.composing && state.commit.empty() &&
      client.Call({kProtocolVersion, Command::SetAscii, current, {0}}, state) && !state.ascii;
  const Request letter{kProtocolVersion, Command::Key, current, {'n'}, 1000};
  const Request select{kProtocolVersion, Command::Key, current, {'1'}, 1002};
  const bool replay = ascii && client.Call(letter, state) && state.preedit == L"n" &&
      client.Call({kProtocolVersion, Command::Health}, state) &&
      client.Call(letter, state) && state.preedit == L"n" &&
      client.Call({kProtocolVersion, Command::Key, current, {'i'}, 1001}, state) &&
      client.Call(select, state) && state.commit == L"你" &&
      client.Call({kProtocolVersion, Command::Place, current}, state) &&
      client.Call(select, state) && state.commit == L"你" &&
      client.Call(letter, state) && !state.handled && state.commit.empty();
  const Request next{kProtocolVersion, Command::Key, current, {'n'}, 1003};
  const bool reset = replay &&
      client.Call({kProtocolVersion, Command::Clear, current, {0, -1}}, state) && !state.handled &&
      client.Call(select, state) && state.commit == L"你" &&
      client.Call({kProtocolVersion, Command::Clear, current}, state) && state.handled &&
      client.Call(select, state) && !state.handled && state.commit.empty() &&
      client.Call(next, state) && state.preedit == L"n" &&
      client.Call({kProtocolVersion, Command::Blur, current}, state) && state.handled &&
      !state.composing && state.preedit.empty() &&
      client.Call({kProtocolVersion, Command::Focus, current}, state) && !state.composing &&
      client.Call(next, state) && !state.handled && state.preedit.empty() &&
      client.Call(select, state) && !state.handled && state.commit.empty();
  if (replaced) client.Call({kProtocolVersion, Command::Close, current}, state);
  DestroyWindow(window);
  UnregisterClassW(kClientWindowClass, module);
  return Check(recovered, "same-window reconnect invalidates abandoned session") &
      Check(reset, "clear and blur retire prior input without permitting replay") &
      Check(replay, "input retry survives interleaved traffic and ignores stale requests") &
      Check(separated, "preedit shows an apostrophe between syllables and keeps the caret at the end") &
      Check(stale && selected, "stale selection is ignored and current selection still works") &
      Check(ascii, "backend leaves ASCII keys from older clients to Windows") &
      Check(placement, "placement can clear and recover on the same session");
}

bool TestTextService(HMODULE library, bool tray, bool menu_request, bool placement_probe, bool activate_window,
                     HANDLE cold_start, bool focus_warmup, HANDLE resume, int burst_count, std::wstring_view startup_mode) {
  using namespace hanlin;
  using GetFactory = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
  const auto factory_entry = reinterpret_cast<GetFactory>(GetProcAddress(library, "DllGetClassObject"));
  ComPtr<IClassFactory> factory;
  ComPtr<ITfTextInputProcessorEx> service;
  ComPtr<ITfKeyEventSink> keys;
  if (!factory_entry || !CheckResult(factory_entry(kTip, IID_PPV_ARGS(&factory)), "TIP factory") ||
      !CheckResult(factory->CreateInstance(nullptr, IID_PPV_ARGS(&service)), "TIP instance") ||
      !CheckResult(service.As(&keys), "key interface")) return false;

  ComPtr<ITfThreadMgrEx> manager;
  TfClientId client = TF_CLIENTID_NULL;
  ComPtr<ITfDocumentMgr> document;
  ComPtr<ITfContext> context;
  ComPtr<Store> store;
  store.Attach(new Store());
  TfEditCookie initial = 0;
  if (!CheckResult(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager)), "thread manager") ||
      !CheckResult(manager->ActivateEx(&client, TF_TMAE_UIELEMENTENABLEDONLY), "activate test thread") ||
      !CheckResult(manager->CreateDocumentMgr(&document), "document manager") ||
      !CheckResult(document->CreateContext(client, 0, static_cast<ITextStoreACP*>(store.Get()), &context, &initial), "context") ||
      !CheckResult(document->Push(context.Get()), "push context") ||
      !CheckResult(manager->SetFocus(document.Get()), "focus test document")) return false;

  ComPtr<ITfThreadMgr> test_manager;
  test_manager.Attach(new ThreadManager(manager.Get(), placement_probe));
  ComPtr<ITfCompartment> conversion;
  if (focus_warmup) {
    ComPtr<ITfCompartmentMgr> compartments;
    if (FAILED(manager.As(&compartments)) || FAILED(compartments->GetCompartment(
            GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, &conversion))) return false;
    VARIANT mode{};
    mode.vt = VT_I4;
    mode.lVal = 0;
    if (FAILED(conversion->SetValue(client, &mode))) return false;
  }
  if (!CheckResult(service->ActivateEx(test_manager.Get(), client,
      ((tray && !menu_request) || placement_probe || startup_mode == L"--cold-popup" ||
       startup_mode == L"--cold-offline") ? 0 : TF_TMF_UIELEMENTENABLEDONLY), "activate test TIP")) return false;

  if (tray) {
    ComPtr<ITfLangBarItemMgr> bar;
    ComPtr<ITfLangBarItem> item;
    ComPtr<ITfLangBarItemButton> button;
    TF_LANGBARITEMINFO info{};
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const bool opened =
        CheckResult(manager.As(&bar), "language bar manager") &&
        CheckResult(bar->GetItem(GUID_LBI_INPUTMODE, &item), "language bar mode item") &&
        CheckResult(item->GetInfo(&info), "language bar mode identity") &&
        IsEqualCLSID(info.clsidService, kTip) &&
        (info.dwStyle & TF_LBI_STYLE_BTN_MENU) != 0 &&
        CheckResult(item.As(&button), "language bar button") &&
        (menu_request ? button->InitMenu(nullptr) :
         button->OnClick(TF_LBI_CLK_RIGHT, {work.right - 30, work.bottom}, &work)) == S_OK;
    service->Deactivate();
    document->Pop(TF_POPF_ALL);
    manager->Deactivate();
    return Check(opened, menu_request ?
        "HanLin TSF menu request reaches the desktop menu in a UI-element host" :
        "HanLin TSF mode button right-click reaches the desktop menu");
  }

  struct KeyResult { bool succeeded; bool tested; bool eaten; };
  ITfContext* key_context = context.Get();
  auto send_key = [&](UINT vk, std::initializer_list<UINT> held, bool release = false,
                      LPARAM flags = 0, bool preview_only = false) {
    BYTE original[256]{};
    GetKeyboardState(original);
    BYTE keyboard[256]{};
    for (UINT modifier : held) keyboard[modifier] = 0x80;
    SetKeyboardState(keyboard);
    const auto scan = static_cast<LPARAM>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) & 0xff);
    const auto param = (scan << 16) | 1 | flags | (release ? (3ULL << 30) : 0);
    BOOL tested = FALSE;
    BOOL eaten = FALSE;
    const auto test = release ? keys->OnTestKeyUp(key_context, vk, static_cast<LPARAM>(param), &tested) :
        keys->OnTestKeyDown(key_context, vk, static_cast<LPARAM>(param), &tested);
    const auto result = preview_only ? S_OK :
        release ? keys->OnKeyUp(key_context, vk, static_cast<LPARAM>(param), &eaten) :
            keys->OnKeyDown(key_context, vk, static_cast<LPARAM>(param), &eaten);
    SetKeyboardState(original);
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    return KeyResult{SUCCEEDED(test) && SUCCEEDED(result), tested != FALSE, eaten != FALSE};
  };
  auto key = [&](UINT vk, bool shift = false, bool expect_eaten = true) {
    const auto result = send_key(vk, shift ? std::initializer_list<UINT>{VK_SHIFT, VK_LSHIFT} :
                                            std::initializer_list<UINT>{});
    const bool passed = result.succeeded && result.eaten == expect_eaten &&
        (!expect_eaten || result.tested);
    if (!passed) std::printf("key 0x%x tested=%d eaten=%d expected=%d\n",
                            vk, result.tested, result.eaten, expect_eaten);
    return passed;
  };
  auto keys_for = [&](std::string_view spelling) {
    for (const unsigned char vk : spelling)
      if (!key(vk)) return false;
    return true;
  };
  if (burst_count) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    std::wstring expected;
    bool complete = true;
    for (int i = 0; i < burst_count && complete; ++i) {
      for (const auto vk : std::string_view("NIHAO1")) {
        const auto start = Clock::now();
        complete = key(vk);
        const auto up = send_key(vk, {}, true);
        complete = complete && up.succeeded;
        times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        if (!complete) break;
      }
      expected += L"你好";
      complete = complete && store->text == expected;
    }
    std::printf("slowest key index=%zu first=%.2f ms\n",
        static_cast<size_t>(std::max_element(times.begin(), times.end()) - times.begin()), times.front());
    std::sort(times.begin(), times.end());
    std::printf("TSF keys=%zu p50=%.2f p95=%.2f p99=%.2f max=%.2f ms\n", times.size(),
        times[times.size()/2], times[times.size()*95/100], times[times.size()*99/100], times.back());
    service->Deactivate();
    document->Pop(TF_POPF_ALL);
    manager->Deactivate();
    return Check(complete, "consecutive identical phrases committed exactly once each");
  }
  if (cold_start) {
    const bool mid = startup_mode == L"--mid-spelling";
    bool complete = !resume || (keys_for("NIHAO1") && store->text == L"你好");
    if (mid) {
      for (const auto vk : std::string_view("QINGBANGWODAKKAIZHEGEWENJIA")) {
        complete = complete && key(vk);
        const auto up = send_key(vk, {}, true);
        complete = complete && up.succeeded && !up.tested && !up.eaten;
      }
    }
    ComPtr<ITfActiveLanguageProfileNotifySink> profile;
    if (startup_mode == L"--reconnect")
      complete = complete && SUCCEEDED(service.As(&profile)) &&
          SUCCEEDED(profile->OnActivated(kTip, kProfile, FALSE));
    const bool offline = startup_mode == L"--cold-offline";
    const bool popup = startup_mode == L"--cold-popup";
    const bool series = startup_mode == L"--cold-series";
    const bool staged = startup_mode == L"--cold-edit" || popup || series || offline;
    std::wstring prefix;
    if (staged) {
      // The launcher cannot start the engine until these edits have returned.
      complete = complete && keys_for("MA") && key(VK_ESCAPE) && store->text.empty() &&
          keys_for("NIHAO") && send_key(VK_BACK, {VK_CONTROL}).eaten && store->text.empty() &&
          keys_for("MA") && SUCCEEDED(keys->OnSetFocus(FALSE)) &&
          SUCCEEDED(keys->OnSetFocus(TRUE)) && store->text.empty();
      if (popup && complete) {
        auto tap = [&] {
          return !send_key(VK_LSHIFT, {VK_SHIFT, VK_LSHIFT}, false, 0, true).tested &&
              send_key(VK_LSHIFT, {}, true).eaten;
        };
        prefix = L"abc";
        complete = keys_for("ABC") && tap() && store->text == prefix &&
            !send_key('N', {}).tested && tap() && keys_for("MA");
        store->SelectRange(0, 0);
        store->SelectRange(3, 3);
        complete = complete && !send_key(VK_SPACE, {}).tested && store->text == prefix;
      } else if (!offline && !series && complete) {
        // A refresh can replace a preedit without moving the caret.
        complete = key('N') && store->text == L"n";
        if (complete) store->RefreshLastCharacter(L'你');
        prefix = L"你";
        complete = complete && key(VK_ESCAPE, false, false) && store->text == prefix &&
            keys_for("MA") && key(VK_RETURN) && store->text == prefix + L"ma";
        prefix += L"ma";
      }
      if (series) {
        complete = complete && keys_for("NIHAO NIHAO1NIHAO1NIHAO") && key(VK_OEM_COMMA) && key('1');
      } else {
        complete = complete && keys_for("NIX") && key(VK_BACK) && keys_for("HAO1") && key(VK_BACK) && key('1');
      }
      if (popup || offline) complete = complete && store->text == prefix;
      if (series || offline) store->reject_next_write = true;
      complete = Check(complete, "cold edit accepts input and cancels stale text before host startup");
    }
    complete = SetEvent(cold_start) && complete;
    if (resume) complete = complete && WaitForSingleObject(resume, 8000) == WAIT_OBJECT_0;
    if (complete && profile)
      complete = SUCCEEDED(profile->OnActivated(kTip, kProfile, TRUE));
    if (complete && focus_warmup) {
      const auto native_mode = [&] {
        VARIANT mode{};
        const bool native = SUCCEEDED(conversion->GetValue(&mode)) &&
            mode.vt == VT_I4 && (mode.lVal & TF_CONVERSIONMODE_NATIVE);
        VariantClear(&mode);
        return native;
      };
      bool warmed = false;
      if (!native_mode()) {
        const auto deadline = GetTickCount64() + 4000;
        do {
          MSG message{};
          while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
          if ((warmed = native_mode())) break;
          Sleep(10);
        } while (GetTickCount64() < deadline);
      }
      complete = Check(warmed, "focus opens a session after the host starts, before any keyboard event");
    }
    const auto expected = prefix + (offline ? L"nihao1" : series ? L"你好你好你好你好，" :
                                    mid ? L"你好请帮我打开这个文件" : resume ? L"你好你好" : L"你好");
    complete = complete && (staged || keys_for(mid ? "N1" : "NIHAO1"));
    if (complete && !resume && !focus_warmup && store->text != expected) {
      // Deliver the readiness notification just like a real TSF editor.
      const auto deadline = GetTickCount64() + (offline ? 10500 : 8000);
      while (store->text != expected) {
        const auto now = GetTickCount64();
        if (now >= deadline || MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(deadline - now),
                QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_OBJECT_0) break;
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
      }
    }
    complete = complete && store->text == expected && !store->reject_next_write;
    if (complete && staged && !offline)
      complete = keys_for("NIHAO1") && store->text == expected + L"你好";
    if (!complete) std::printf("cold result length=%zu, expected before repeat=%zu\n",
                               store->text.size(), expected.size());
    service->Deactivate();
    document->Pop(TF_POPF_ALL);
    manager->Deactivate();
    return Check(complete, offline ? "unavailable host returns literal input once" :
                           mid ? "in-flight spelling survives restart without repeating the previous commit" :
                                 "first spelling survives delayed host startup and commits once");
  }
  auto host_key = [&](UINT vk, std::initializer_list<UINT> held = {}, bool release = false,
                      LPARAM flags = 0) {
    const auto result = send_key(vk, held, release, flags);
    const bool passed = result.succeeded && !result.tested && !result.eaten;
    if (!passed) std::printf("host key 0x%x release=%d tested=%d eaten=%d\n",
                            vk, release, result.tested, result.eaten);
    return passed;
  };
  auto shift_press = [&] {
    const auto result = send_key(VK_LSHIFT, {VK_SHIFT, VK_LSHIFT}, false, 0, true);
    return result.succeeded && !result.tested;
  };
  auto function_keys = [&] {
    bool passed = true;
    for (UINT vk = VK_F1; vk <= VK_F12; ++vk)
      passed &= host_key(vk) & host_key(vk, {}, true) &
          host_key(vk, {VK_SHIFT, VK_LSHIFT}) & host_key(vk, {}, true) &
          host_key(vk, {VK_CONTROL}) & host_key(vk, {}, true) &
          host_key(vk, {VK_MENU}) & host_key(vk, {}, true);
    return passed;
  };

  if (placement_probe) {
    const HWND previous_foreground = GetForegroundWindow();
    const auto window = CreateWindowExW(0, L"STATIC", L"HanLin focus regression",
        WS_OVERLAPPEDWINDOW, 105, 90, 600, 340, nullptr, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (activate_window) {
      ShowWindow(window, SW_SHOW);
      // Keep the probe window above the shell's own windows so the focus click
      // below lands on it rather than on whatever was covering that area.
      SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      // The probe is usually started by a background process; attach to the
      // current foreground thread first so the isolated window can take focus
      // the same way it does when a user launches the harness.
      const auto switch_to = reinterpret_cast<void(WINAPI*)(HWND, BOOL)>(
          GetProcAddress(GetModuleHandleW(L"user32.dll"), "SwitchToThisWindow"));
      for (int attempt = 0; attempt < 20 && GetForegroundWindow() != window; ++attempt) {
        const HWND foreground = GetForegroundWindow();
        const DWORD foreground_thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
        const DWORD current_thread = GetCurrentThreadId();
        const bool attached = foreground_thread && foreground_thread != current_thread &&
            AttachThreadInput(current_thread, foreground_thread, TRUE);
        if (attempt == 0) {
          // A background launch has no foreground rights; a synthetic Alt tap clears
          // the foreground lock the same way the shell does for a real user.
          keybd_event(VK_MENU, 0, 0, 0);
          keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        }
        SetForegroundWindow(window);
        BringWindowToTop(window);
        SetFocus(window);
        if (attached) AttachThreadInput(current_thread, foreground_thread, FALSE);
        if (GetForegroundWindow() != window && switch_to) switch_to(window, TRUE);
        if (GetForegroundWindow() != window) Sleep(40);
      }
      const HWND active = GetForegroundWindow();
      std::printf("activation: window=%p foreground=%p same=%d\n", (void*)window, (void*)active, active == window);
      if (active != window) {
        // When the harness is launched by a background shell the foreground lock
        // can still refuse the switch; a real click inside the window is input the
        // shell cannot fake away, so the window takes focus the user way.
        RECT rect{};
        GetWindowRect(window, &rect);
        POINT saved{};
        GetCursorPos(&saved);
        SetCursorPos((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        SetCursorPos(saved.x, saved.y);
        for (int attempt = 0; attempt < 20 && GetForegroundWindow() != window; ++attempt) Sleep(20);
        std::printf("activation click: foreground=%p same=%d\n", (void*)GetForegroundWindow(), GetForegroundWindow() == window);
        SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      }
    }
    store->view_window = window;
    ComPtr<ITfDocumentMgr> previous;
    manager->AssociateFocus(window, document.Get(), &previous);
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    manager->SetFocus(document.Get());
    struct Popup { int role; HWND window; RECT rect; };
    auto popup = [](int role, ULONGLONG timeout = 1500) {
      Popup found{role, nullptr, {}};
      const auto deadline = GetTickCount64() + timeout;
      do {
        EnumWindows([](HWND window, LPARAM param) -> BOOL {
          auto& found = *reinterpret_cast<Popup*>(param);
          if (!IsWindowVisible(window) ||
              GetPropW(window, L"WeaselColorPPanelRole") !=
                  reinterpret_cast<HANDLE>(static_cast<INT_PTR>(found.role))) return TRUE;
          found.window = window;
          GetWindowRect(window, &found.rect);
          return FALSE;
        }, reinterpret_cast<LPARAM>(&found));
        if (found.window) break;
        Sleep(20);
      } while (GetTickCount64() < deadline);
      return found;
    };
    bool passed = Check(window != nullptr, "isolated test window");
    if (activate_window) passed &= Check(GetForegroundWindow() == window, "isolated foreground window");
    const auto writable = key('N') && function_keys();
    const auto caret = popup(1).rect;
    const bool canceled = key(VK_ESCAPE);
    if (!writable || !canceled || abs(caret.left - 220) >= 40 || abs(caret.top - 158) >= 45)
      std::printf("caret popup: (%ld,%ld)-(%ld,%ld) composing=%d canceled=%d\n",
          caret.left, caret.top, caret.right, caret.bottom, writable, canceled);
    passed &= Check(writable && abs(caret.left - 220) < 40 && abs(caret.top - 158) < 45 &&
        canceled, "writable context anchors the popup to the text caret; F1-F12 pass");
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONEAREST), &monitor);
    const auto work = monitor.rcWork;
    Client client_transport;
    uint64_t detached_session = 0;
    if (activate_window) {
      key_context = nullptr;
      bool detached = keys_for("NIHAO") && function_keys();
      const auto fallback = popup(1).rect;
      detached &= !IsRectEmpty(&fallback) &&
          abs((fallback.left + fallback.right) - (work.left + work.right)) < 10 &&
          fallback.top > work.top + (work.bottom - work.top) * 3 / 4 &&
          fallback.bottom <= work.bottom;
      detached &= key('1') && store->text.empty();
      passed &= Check(detached, "no editor shows candidates centered in the lower work area; selection edits no document");
      // Without editable text a Shift tap is not a mode switch: it goes to the
      // app like any shortcut and the mode stays Chinese, so the spelling still
      // composes in Chinese afterwards (nothing was toggled).
      const auto tap_through = [&]() {
        if (!shift_press()) return false;
        const auto tap = send_key(VK_LSHIFT, {}, true);
        return tap.succeeded && !tap.tested && !tap.eaten;
      };
      const bool preserved = tap_through() && tap_through() && keys_for("NIHAO") &&
          key(VK_ESCAPE) && function_keys() && store->text.empty();
      passed &= Check(preserved, "standalone Shift leaves the mode alone outside a text context; F1-F12 still pass");
    } else {
      // Drive real layered windows without taking focus from another application.
      State reply;
      client_transport.Call({kProtocolVersion, Command::Open}, reply);
      detached_session = reply.session;
      const auto call = [&](Command command, std::array<int32_t, 6> args) {
        return client_transport.Call({kProtocolVersion, command, detached_session, args}, reply) &&
               reply.session == detached_session;
      };
      const LONG x = (work.left + work.right) / 2;
      const LONG y = work.top + (work.bottom - work.top) * 4 / 5;
      passed &= Check(detached_session && call(Command::SetAscii, {1, 1}) &&
          call(Command::SetAscii, {0, 1}) && call(Command::Key, {'n'}) && reply.composing &&
          call(Command::Place, {x, y - 1, x + 1, y, kVisiblePlacement | kCenterPlacement | kDetachedPlacement}),
          "detached candidate and mode feedback received by the backend");
    }
    const bool menu_started = !activate_window || keys_for("NIHAO");
    const auto menu = popup(1);
    const auto tip = popup(2, 0);
    std::printf("detached windows: started=%d tip=%p menu=%p\n", menu_started, (void*)tip.window, (void*)menu.window);
    passed &= Check(menu_started && menu.window && (!activate_window || !tip.window),
        "Shift taps outside a text context show no mode icon; floating candidates stay");
    passed &= Check(menu.window && !(GetWindowLongPtrW(menu.window, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
        "floating candidates remain interactive");
    Sleep(1200);
    passed &= Check(menu.window && IsWindowVisible(menu.window),
        "floating candidates stay visible after 1.2 seconds");
    if (activate_window) key(VK_ESCAPE);
    else {
      State reply;
      client_transport.Call({kProtocolVersion, Command::Close, detached_session}, reply);
    }
    key_context = context.Get();
    store->reject_write_lock = true;
    const bool changed_under_lock = shift_press() && send_key(VK_LSHIFT, {}, true).tested && host_key('N');
    const auto editor_tip = popup(2);
    const auto shown_at = GetTickCount64();
    store->reject_write_lock = false;
    passed &= Check(changed_under_lock && editor_tip.window &&
        editor_tip.rect.right <= 220 && 220 - editor_tip.rect.right < 18 &&
        editor_tip.rect.top >= 158 && editor_tip.rect.top - 158 < 18,
        "idle Shift switches under a denied write lock and shows its icon below the caret on the left");
    ComPtr<ITfTextLayoutSink> layout;
    service.As(&layout);
    bool intermediate = false;
    RECT moved{};
    auto follow = [&](LONG x, LONG y) {
      store->test_caret = {x, y - 18, x + 2, y};
      if (layout) layout->OnLayoutChange(context.Get(), TF_LC_CHANGE, nullptr);
      for (int step = 0; step < 32; ++step) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        GetWindowRect(editor_tip.window, &moved);
        if (moved.left > editor_tip.rect.left && moved.right < x - 20) intermediate = true;
        Sleep(10);
      }
      return IsWindowVisible(editor_tip.window) && moved.right <= x && x - moved.right < 18 &&
             moved.top >= y && moved.top - y < 18;
    };
    passed &= Check(follow(420, 158), "mode tip follows horizontal caret movement");
    passed &= Check(follow(265, 205), "mode tip follows the caret on the next line");
    std::printf("mode tip intermediate frames=%d\n", intermediate);
    while (GetTickCount64() - shown_at < 3250 && IsWindowVisible(editor_tip.window)) Sleep(20);
    passed &= Check(!IsWindowVisible(editor_tip.window), "caret movement does not restart mode tip lifetime");
    shift_press();
    send_key(VK_LSHIFT, {}, true);
    passed &= Check(popup(2).window && follow(365, 180), "Chinese mode tip also follows the caret");
    service->Deactivate();
    DestroyWindow(window);
    if (activate_window && previous_foreground) SetForegroundWindow(previous_foreground);
    document->Pop(TF_POPF_ALL);
    manager->Deactivate();
    return passed;
  }

  bool passed = true;
  const bool clipboard = host_key('C', {VK_LCONTROL}) & host_key('V', {VK_RCONTROL}) &
      host_key('X', {VK_CONTROL}) & host_key(VK_INSERT, {VK_SHIFT}) &
      host_key(VK_INSERT, {VK_CONTROL});
  const bool navigation = host_key('L', {VK_CONTROL}) & host_key(VK_LEFT, {}, false, 1L << 29) &
      host_key('E', {VK_LWIN}) & host_key(VK_F2) & host_key(VK_F10, {VK_SHIFT}) &
      host_key(VK_HOME, {VK_SHIFT}) & host_key(VK_BACK, {VK_CONTROL}) &
      host_key('3', {VK_CONTROL, VK_SHIFT});
  passed &= Check(clipboard && navigation && function_keys() && store->text.empty(),
                  "host shortcuts pass both TSF preview and delivery");

  const bool shift_chord = shift_press() && host_key(VK_CONTROL, {VK_SHIFT}) &&
      host_key('V', {VK_SHIFT, VK_CONTROL}) && host_key(VK_CONTROL, {VK_SHIFT}, true) &&
      host_key(VK_LSHIFT, {}, true);
  passed &= Check(shift_chord && key('N') && key(VK_ESCAPE) && store->text.empty(),
                  "a shortcut chord leaves Chinese mode unchanged");
  const bool shift_to_ascii = shift_press() && send_key(VK_LSHIFT, {}, true).tested;
  bool ascii_passthrough = shift_to_ascii;
  store->reject_write_lock = true;
  for (const UINT vk : std::initializer_list<UINT>{'A', 'Z', '0', '9', VK_OEM_1, VK_OEM_2, VK_OEM_3,
                       VK_OEM_4, VK_OEM_5, VK_OEM_6, VK_OEM_7, VK_OEM_PLUS,
                       VK_OEM_COMMA, VK_OEM_MINUS, VK_OEM_PERIOD, VK_NUMPAD3,
                       VK_DECIMAL, VK_DIVIDE, VK_CAPITAL, VK_TAB, VK_RETURN, VK_BACK}) {
    ascii_passthrough &= host_key(vk) && host_key(vk, {}, true);
  }
  ascii_passthrough &= shift_press() && host_key('N', {VK_SHIFT, VK_LSHIFT}) &&
      host_key(VK_OEM_2, {VK_SHIFT, VK_LSHIFT}) && host_key(VK_LSHIFT, {}, true) &&
      host_key('C', {VK_CONTROL}) && host_key(VK_LEFT) && store->text.empty();
  store->reject_write_lock = false;
  const bool shift_to_chinese = shift_press() && send_key(VK_LSHIFT, {}, true).tested;
  passed &= Check(ascii_passthrough && shift_to_chinese && key('N') && function_keys() && key(VK_ESCAPE),
                  "standalone Shift taps still toggle both input modes");

  // Re-enter the TIP with the previous Rime session left in English.
  const bool english = shift_press() && send_key(VK_LSHIFT, {}, true).tested && host_key('N');
  const bool refocus = SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE)) &&
      host_key('N');
  passed &= Check(english && refocus, "ordinary refocus keeps a deliberate Shift toggle");
  const bool reactivated = SUCCEEDED(service->Deactivate()) &&
      SUCCEEDED(service->ActivateEx(test_manager.Get(), client, TF_TMF_UIELEMENTENABLEDONLY));
  const auto chinese_first_key = [&] {
    ComPtr<ITfCompartmentMgr> compartments;
    ComPtr<ITfCompartment> mode;
    VARIANT value{};
    if (FAILED(manager.As(&compartments)) || FAILED(compartments->GetCompartment(
            GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, &mode))) return false;
    const bool native = SUCCEEDED(mode->GetValue(&value)) && value.vt == VT_I4 &&
        (value.lVal & TF_CONVERSIONMODE_NATIVE);
    VariantClear(&value);
    const bool composing = key('N') && store->text == L"n";
    return composing && key(VK_ESCAPE) && store->text.empty() && native;
  };
  passed &= Check(reactivated && chinese_first_key(),
                  "TIP reactivation restores native mode and composes the very first key");

  ComPtr<ITfActiveLanguageProfileNotifySink> profile;
  const bool switched = SUCCEEDED(service.As(&profile)) && shift_press() &&
      send_key(VK_LSHIFT, {}, true).tested && host_key('N') &&
      SUCCEEDED(profile->OnActivated(kTip, GUID_NULL, TRUE)) && host_key('N') &&
      SUCCEEDED(profile->OnActivated(kTip, kProfile, FALSE)) && host_key('N') &&
      SUCCEEDED(profile->OnActivated(kTip, kProfile, TRUE));
  passed &= Check(switched && chinese_first_key(),
                  "returning to the HanLin profile resets an existing English session");

  const bool composed = keys_for("NIHAO");
  const auto preedit = store->text;
  const bool composed_clipboard = host_key('C', {VK_CONTROL}) && host_key('C', {}, true) &&
      host_key('V', {VK_CONTROL}) && host_key('V', {}, true) && host_key(VK_INSERT, {VK_SHIFT}) &&
      host_key(VK_INSERT, {}, true);
  passed &= Check(composed && composed_clipboard && store->text == preedit,
                  "clipboard shortcuts and their releases pass during composition");
  store->reject_write_lock = true;
  const bool passed_through = composed && key('1', false, false) && store->text == preedit;
  store->reject_write_lock = false;
  passed &= Check(passed_through && key('1') && store->text == L"你好", "denied edit lock leaves candidate available");

  const auto before_rejected_commit = store->text;
  const bool pending = keys_for("NIHAO");
  store->rejects_remaining = 1;
  passed &= Check(pending && key('1') && !store->rejects_remaining, "transient rejection triggered");
  passed &= Check(store->text == before_rejected_commit + L"你好", "commit completed during selection");
  passed &= Check(key('N') && key(VK_ESCAPE) && store->text == L"你好你好",
                  "transient write failure retries the text once");

  const bool composing_back = keys_for("NIHAO");
  const auto backspace = send_key(VK_BACK, {VK_CONTROL});
  const bool empty_backspace = host_key(VK_BACK, {VK_CONTROL});
  passed &= Check(composing_back && backspace.succeeded && backspace.tested && backspace.eaten &&
                      empty_backspace && store->text == L"你好你好",
                  "Ctrl+Backspace clears the entire composition without editing committed text");

  const bool unfinished = keys_for("NIHAO");
  const bool focus_changed = unfinished &&
      SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE));
  passed &= Check(focus_changed && key('N') && key(VK_ESCAPE) && store->text == L"你好你好",
                  "focus change invalidates an unfinished composition");

  store->SetReadOnly(true);
  passed &= Check(key('N', false, false) && store->text == L"你好你好", "readonly input passes its key to the host");
  store->SetReadOnly(false);
  passed &= Check(keys_for("KEAI") && key(VK_OEM_COMMA) && keys_for("SUNXIAOCHUAN") &&
                      key(VK_NUMPAD2) && key(VK_NUMPAD5) && key(VK_NUMPAD8) && key(VK_OEM_PERIOD) &&
                      keys_for("NIHAO1") && store->text == L"你好你好可爱，孙笑川258。你好",
                  "mixed sentence typed and submitted in TSF");
  passed &= Check(key('V', true) && key(VK_NUMPAD2) && key(VK_ADD) &&
                      key(VK_NUMPAD3) && key(VK_SPACE) && store->text == L"你好你好可爱，孙笑川258。你好5",
                  "V calculator submitted in TSF with numeric keypad operators");
  const auto before_late_failure = store->text;
  const bool ready = keys_for("NIHAO");
  store->fail_after_write = true;
  passed &= Check(ready && key('1') && !store->fail_after_write && key('N') && key(VK_ESCAPE) &&
                  store->text == before_late_failure + L"你好",
                  "a write reported as failed after insertion is not replayed on the next key");
  const bool retry_ready = keys_for("NIHAO");
  store->rejects_remaining = 2;
  passed &= Check(retry_ready && key('1') && !store->rejects_remaining, "retry stops after a second rejection");
  const auto after_rejection = store->text;
  passed &= Check(SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE)) &&
                  key('N') && key(VK_ESCAPE) && store->text == after_rejection,
                  "focus change never replays a rejected commit");
  passed &= Check(store->starts == store->ends, "composition balanced after commit and cancel");
  const auto before_refresh = store->text;
  const bool editing = key('N') && store->text == before_refresh + L"n";
  if (editing) store->RefreshLastCharacter(L'你');
  passed &= Check(editing && SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE)) &&
                  store->text == before_refresh + L"你",
                  "focus loss preserves text already replaced by the editor");
  service->Deactivate();
  test_manager.Attach(new ThreadManager(manager.Get(), true));
  if (!CheckResult(service->ActivateEx(test_manager.Get(), client, 0), "activate popup TIP")) return false;
  const auto prior = store->text;
  const auto writes = store->writes;
  const auto starts = store->starts;
  const bool popup = keys_for("NIHAO");
  passed &= Check(popup && store->text == prior && writes == store->writes && store->starts == starts,
                  "popup spelling starts no document composition over committed text");
  ComPtr<ITfTextLayoutSink> layout;
  passed &= Check(SUCCEEDED(service.As(&layout)) &&
                  SUCCEEDED(layout->OnLayoutChange(context.Get(), TF_LC_CHANGE, nullptr)) &&
                  SUCCEEDED(layout->OnLayoutChange(context.Get(), TF_LC_CREATE, nullptr)) &&
                  store->text == prior && store->writes == writes,
                  "layout refresh while composing does not submit text");
  store->defer_insert = true;
  const bool confirmed = popup && key('1');
  std::printf("popup confirmation writes=%d added=%zu\n", store->writes - writes,
              store->text.size() - prior.size());
  passed &= Check(confirmed && !store->defer_insert && store->writes == writes + 1 && store->text == prior + L"你好",
                  "delayed popup insertion is submitted only once even on failure");
  const auto after_delayed = store->text;
  passed &= Check(keys_for("NIHAO1") && keys_for("NIHAO") &&
                  SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE)) &&
                  keys_for("NIHAO1") && store->text == after_delayed + L"你好你好" && store->starts == store->ends,
                  "popup refocus cancels pending spelling and preserves intentional repeats");
  const auto saved = store->text;
  const auto end = static_cast<LONG>(saved.size());
  const auto prior_starts = store->starts;
  store->SelectRange(end - 4, end);
  passed &= Check(keys_for("NIHAO") && store->text == saved && key(VK_ESCAPE) &&
                  store->text == saved && store->starts == prior_starts,
                  "popup cancellation preserves the original selection and its text");
  store->SelectRange(end - 4, end);
  passed &= Check(keys_for("NIHAO1") && store->text == saved.substr(0, end - 4) + L"你好",
                  "popup confirmation replaces a selection exactly once");
  const auto replaced = store->text;
  const bool spelling = keys_for("NIHAO");
  store->SelectRange(0, 0);
  passed &= Check(spelling && host_key(VK_SPACE) && store->text == replaced,
                  "moving the caret cancels the popup without committing into the new location");
  service->Deactivate();
  document->Pop(TF_POPF_ALL);
  manager->Deactivate();
  return passed;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const std::wstring_view option = argc >= 3 ? argv[2] : L"";
  if (argc == 3 && option == L"--relearn") return TestRelearning() ? 0 : 1;
  const int burst = option == L"--stress" ? 1667 : option == L"--burst" ? 100 : 0;
  const bool warmup = option == L"--focus-warmup";
  const bool reconnect = argc == 5 && (option == L"--mid-spelling" ||
      option == L"--idle-restart" || option == L"--reconnect");
  const bool cold = reconnect || (argc == 4 && (option == L"--cold-start" || option == L"--cold-edit" ||
      option == L"--cold-popup" || option == L"--cold-series" || option == L"--cold-offline" || warmup));
  const bool menu_request = option == L"--tray-init";
  const bool placement = option == L"--placement" || option == L"--overlay";
  const bool tray = option == L"--tray" || menu_request;
  if (argc != 2 && !(argc == 3 && (burst || tray || placement)) && !cold) {
    std::fputs("Usage: HanLinFrontendRegression.exe <HanLinTip.dll> "
               "[--relearn | --burst | --stress | --tray | --tray-init | --placement | --overlay | --cold-start <event> | --cold-edit <event> | --cold-popup <event> | --cold-series <event> | --cold-offline <event> | --focus-warmup <event> | --reconnect <pause> <resume> | --idle-restart <pause> <resume> | --mid-spelling <pause> <resume>]\n"
               "Start HanLinHost with an isolated --user-data before running this probe.\n", stderr);
    return 2;
  }
  if (!CheckResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), "COM apartment")) return 2;
  const auto library = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto start = cold ? OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[3]) : nullptr;
  const bool transport = burst || tray || placement || cold || (TestTransport() && TestPinyin());
  const auto resume = reconnect ? OpenEventW(SYNCHRONIZE, FALSE, argv[4]) : nullptr;
  const bool text = library && (!reconnect || resume) && (!cold || start) &&
      TestTextService(library, tray, menu_request, placement, option == L"--placement", start, warmup, resume, burst, option);
  if (resume) CloseHandle(resume);
  if (start) CloseHandle(start);
  if (library) FreeLibrary(library);
  CoUninitialize();
  return transport && text ? 0 : 1;
}
