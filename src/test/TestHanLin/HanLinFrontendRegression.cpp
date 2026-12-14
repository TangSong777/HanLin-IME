#include "TsfObjects.h"

#include <textstor.h>

#include <algorithm>
#include <cstdio>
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
    if (reject_write_lock && (lock & TS_LF_READWRITE) == TS_LF_READWRITE) {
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
    if (input && reject_next_commit && std::wstring_view(input, length) == L"你好") {
      reject_next_commit = false;
      return E_FAIL;
    }
    text.replace(start, end - start, input ? input : L"", length);
    if (change) *change = {start, end, start + static_cast<LONG>(length)};
    selected_.acpStart = selected_.acpEnd = start + static_cast<LONG>(length);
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
  HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie,LONG,LONG,RECT* rect,BOOL* clipped) override { *rect = {220,140,222,158}; *clipped = FALSE; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie,RECT* rect) override { *rect = {0,0,1920,1080}; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetWnd(TsViewCookie,HWND* window) override { *window = view_window; return S_OK; }
  HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView*, BOOL* allow) override { *allow = TRUE; ++starts; return S_OK; }
  HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView*, ITfRange*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView*) override { ++ends; return S_OK; }

  std::wstring text;
  HWND view_window = nullptr;
  int starts = 0;
  int ends = 0;
  bool reject_write_lock = false;
  bool reject_next_commit = false;

 private:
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
  if (replaced) client.Call({kProtocolVersion, Command::Close, current}, state);
  DestroyWindow(window);
  UnregisterClassW(kClientWindowClass, module);
  return Check(recovered, "same-window reconnect invalidates abandoned session") &
      Check(separated, "preedit shows an apostrophe between syllables and keeps the caret at the end") &
      Check(stale && selected, "stale selection is ignored and current selection still works") &
      Check(ascii, "backend leaves ASCII keys from older clients to Windows") &
      Check(placement, "placement can clear and recover on the same session");
}

bool TestTextService(HMODULE library, bool tray, bool menu_request, bool placement_probe, bool activate_window,
                     HANDLE cold_start, bool focus_warmup) {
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
      ((tray && !menu_request) || placement_probe) ? 0 : TF_TMF_UIELEMENTENABLEDONLY), "activate test TIP")) return false;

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
  if (cold_start) {
    bool complete = SetEvent(cold_start) != FALSE;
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
    complete = complete && keys_for("NIHAO1") && store->text == L"你好";
    service->Deactivate();
    document->Pop(TF_POPF_ALL);
    manager->Deactivate();
    return Check(complete, "first spelling survives delayed host startup and commits once");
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
    store->reject_write_lock = false;
    passed &= Check(changed_under_lock && editor_tip.window &&
        editor_tip.rect.right <= 220 && 220 - editor_tip.rect.right < 18 &&
        editor_tip.rect.top >= 158 && editor_tip.rect.top - 158 < 18,
        "idle Shift switches under a denied write lock and shows its icon below the caret on the left");
    shift_press();
    send_key(VK_LSHIFT, {}, true);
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

  const bool pending = keys_for("NIHAO");
  const auto before_rejected_commit = store->text;
  store->reject_next_commit = true;
  const bool rejected = pending && key('1') && !store->reject_next_commit && store->text == before_rejected_commit;
  passed &= Check(rejected && key('N') && key(VK_ESCAPE) && store->text == L"你好你好",
                  "transient write failure retries the text once");

  const bool composing_back = keys_for("NIHAO");
  const auto backspace = send_key(VK_BACK, {VK_CONTROL});
  const bool empty_backspace = host_key(VK_BACK, {VK_CONTROL});
  passed &= Check(composing_back && backspace.succeeded && backspace.tested && backspace.eaten &&
                      empty_backspace && store->text == L"你好你好",
                  "Ctrl+Backspace clears the entire composition without editing committed text");

  const bool unfinished = keys_for("NIHAO");
  store->reject_next_commit = true;
  const bool focus_changed = unfinished && key('1') && !store->reject_next_commit &&
      SUCCEEDED(keys->OnSetFocus(FALSE)) && SUCCEEDED(keys->OnSetFocus(TRUE));
  passed &= Check(focus_changed && key('N') && key(VK_ESCAPE) && store->text == L"你好你好",
                  "focus change invalidates an unsubmitted commit");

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
  passed &= Check(store->starts == store->ends, "composition balanced after commit and cancel");
  service->Deactivate();
  document->Pop(TF_POPF_ALL);
  manager->Deactivate();
  return passed;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const std::wstring_view option = argc >= 3 ? argv[2] : L"";
  const bool warmup = option == L"--focus-warmup";
  const bool cold = argc == 4 && (option == L"--cold-start" || warmup);
  const bool menu_request = option == L"--tray-init";
  const bool placement = option == L"--placement" || option == L"--overlay";
  const bool tray = option == L"--tray" || menu_request;
  if (argc != 2 && !(argc == 3 && (tray || placement)) && !cold) {
    std::fputs("Usage: HanLinFrontendRegression.exe <HanLinTip.dll> "
               "[--tray | --tray-init | --placement | --overlay | --cold-start <event> | --focus-warmup <event>]\n"
               "Start HanLinHost with an isolated --user-data before running this probe.\n", stderr);
    return 2;
  }
  if (!CheckResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), "COM apartment")) return 2;
  const auto library = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto start = cold ? OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[3]) : nullptr;
  const bool transport = tray || placement || cold || TestTransport();
  const bool text = library && (!cold || start) &&
      TestTextService(library, tray, menu_request, placement, option == L"--placement", start, warmup);
  if (start) CloseHandle(start);
  if (library) FreeLibrary(library);
  CoUninitialize();
  return transport && text ? 0 : 1;
}
