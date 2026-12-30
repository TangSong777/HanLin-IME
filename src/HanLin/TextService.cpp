#include "TsfObjects.h"
#include "InlinePanel.h"
#include "../include/InputHostCompatibility.h"

#include <X11/keysym.h>

#include <algorithm>
#include <bitset>
#include <functional>
#include <mutex>
#include <new>
#include <optional>

namespace hanlin {
namespace {

constexpr int kShift = 1 << 0;
constexpr int kCaps = 1 << 1;
constexpr int kControl = 1 << 2;
constexpr int kAlt = 1 << 3;
constexpr int kSuper = 1 << 26;
constexpr int kRelease = 1 << 30;
constexpr LPARAM kAltContext = 1L << 29;
constexpr LPARAM kPreviousKeyState = 1L << 30;
constexpr ULONGLONG kShiftTapTimeout = 500;
constexpr UINT kFollowModeTip = WM_APP + 62;
constexpr UINT kTransportReady = WM_APP + 61;
constexpr DWORD kFocusProbeTimeout = 30;
std::mutex notify_class;

enum class CallResult { Success, SessionRejected, NotSent, Unavailable };

class Edit final : public SingleInterface<ITfEditSession> {
 public:
  explicit Edit(std::function<HRESULT(TfEditCookie)> action) : action_(std::move(action)) {}
  HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override { return action_(cookie); }

 private:
  std::function<HRESULT(TfEditCookie)> action_;
};

HRESULT RequestEdit(ITfContext* context, TfClientId client, DWORD flags,
                    std::function<HRESULT(TfEditCookie)> action) {
  if (!context) return E_INVALIDARG;
  ComPtr<ITfEditSession> session;
  session.Attach(new (std::nothrow) Edit(std::move(action)));
  if (!session) return E_OUTOFMEMORY;
  HRESULT applied = E_FAIL;
  const auto requested = context->RequestEditSession(client, session.Get(), flags, &applied);
  return SUCCEEDED(requested) ? applied : requested;
}

DWORD Advise(IUnknown* owner, REFIID iid, IUnknown* sink) {
  ComPtr<ITfSource> source;
  DWORD cookie = kNoCookie;
  if (owner && SUCCEEDED(owner->QueryInterface(IID_PPV_ARGS(&source))))
    source->AdviseSink(iid, sink, &cookie);
  return cookie;
}

void Unadvise(IUnknown* owner, DWORD& cookie) {
  if (cookie == kNoCookie) return;
  ComPtr<ITfSource> source;
  if (owner && SUCCEEDED(owner->QueryInterface(IID_PPV_ARGS(&source))))
    source->UnadviseSink(cookie);
  cookie = kNoCookie;
}

ComPtr<ITfCompartment> GetCompartment(IUnknown* owner, REFGUID id) {
  ComPtr<ITfCompartmentMgr> manager;
  ComPtr<ITfCompartment> result;
  if (owner && SUCCEEDED(owner->QueryInterface(IID_PPV_ARGS(&manager))))
    manager->GetCompartment(id, &result);
  return result;
}

bool ReadInteger(ITfCompartment* compartment, LONG& value) {
  VARIANT data{};
  if (!compartment || FAILED(compartment->GetValue(&data))) return false;
  const bool integer = data.vt == VT_I4;
  if (integer) value = data.lVal;
  VariantClear(&data);
  return integer;
}

bool ContextDisabled(ITfContext* context) {
  if (!context) return true;
  TF_STATUS status{};
  if (FAILED(context->GetStatus(&status)) || (status.dwDynamicFlags & TF_SD_READONLY)) return true;
  for (auto* id : {&GUID_COMPARTMENT_KEYBOARD_DISABLED, &GUID_COMPARTMENT_EMPTYCONTEXT}) {
    LONG value = 0;
    const auto compartment = GetCompartment(context, *id);
    if (ReadInteger(compartment.Get(), value) && value) return true;
  }
  return false;
}

bool IsShiftKey(UINT key) {
  return key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
}

bool PassToHost(UINT key, int modifiers, bool composing) {
  switch (key) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
    case VK_INSERT:
      return true;
  }
  if ((modifiers & (kAlt | kSuper)) || (key >= VK_F1 && key <= VK_F24))
    return true;
  // Ctrl+Backspace is an IME editing key only during an active composition.
  if (modifiers & kControl)
    return key != VK_BACK || (modifiers & kShift) || !composing;
  if ((modifiers & kShift) && (key == VK_DELETE || key == VK_SPACE)) return true;
  switch (key) {
    case VK_BACK: case VK_TAB: case VK_RETURN: case VK_ESCAPE: case VK_SPACE:
    case VK_DELETE: case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
      return !composing;
  }
  return false;
}

int KeySymbol(UINT key, LPARAM data, BYTE* keyboard) {
  const bool extended = (data & (1 << 24)) != 0;
  const UINT scan = static_cast<UINT>((data >> 16) & 0xff);
  if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) return XK_KP_0 + key - VK_NUMPAD0;
  if (key >= VK_F1 && key <= VK_F24) return XK_F1 + key - VK_F1;
  switch (key) {
    case VK_SHIFT: return MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT ? XK_Shift_R : XK_Shift_L;
    case VK_LSHIFT: return XK_Shift_L;
    case VK_RSHIFT: return XK_Shift_R;
    case VK_CAPITAL: return XK_Caps_Lock;
    case VK_ESCAPE: return XK_Escape;
    case VK_RETURN: return extended ? XK_KP_Enter : XK_Return;
    case VK_BACK: return XK_BackSpace;
    case VK_TAB: return XK_Tab;
    case VK_SPACE: return XK_space;
    case VK_LEFT: return extended ? XK_Left : XK_KP_Left;
    case VK_UP: return extended ? XK_Up : XK_KP_Up;
    case VK_RIGHT: return extended ? XK_Right : XK_KP_Right;
    case VK_DOWN: return extended ? XK_Down : XK_KP_Down;
    case VK_PRIOR: return extended ? XK_Page_Up : XK_KP_Page_Up;
    case VK_NEXT: return extended ? XK_Page_Down : XK_KP_Page_Down;
    case VK_HOME: return extended ? XK_Home : XK_KP_Home;
    case VK_END: return extended ? XK_End : XK_KP_End;
    case VK_DELETE: return extended ? XK_Delete : XK_KP_Delete;
    case VK_CLEAR: return XK_KP_Begin;
    case VK_ADD: return XK_KP_Add;
    case VK_SUBTRACT: return XK_KP_Subtract;
    case VK_MULTIPLY: return XK_KP_Multiply;
    case VK_DIVIDE: return XK_KP_Divide;
    case VK_DECIMAL: return XK_KP_Decimal;
    case VK_SEPARATOR: return XK_KP_Separator;
  }
  wchar_t translated[4]{};
  const auto count = ToUnicodeEx(key, scan, keyboard, translated, 4, 4, GetKeyboardLayout(0));
  if (count != 1 || translated[0] < L' ' || translated[0] == 0x7f) return 0;
  if (translated[0] <= 0xff) return translated[0];
  return 0x01000000 | translated[0];
}

struct Key {
  int symbol = 0;
  int modifiers = 0;
  HWND detached_target = nullptr;
};

int KeyModifiers(const BYTE* keyboard, LPARAM data, bool release) {
  int modifiers = release ? kRelease : 0;
  if ((keyboard[VK_SHIFT] | keyboard[VK_LSHIFT] | keyboard[VK_RSHIFT]) & 0x80)
    modifiers |= kShift;
  if ((keyboard[VK_CONTROL] | keyboard[VK_LCONTROL] | keyboard[VK_RCONTROL]) & 0x80)
    modifiers |= kControl;
  if (((keyboard[VK_MENU] | keyboard[VK_LMENU] | keyboard[VK_RMENU]) & 0x80) ||
      (data & kAltContext))
    modifiers |= kAlt;
  if ((keyboard[VK_LWIN] | keyboard[VK_RWIN]) & 0x80) modifiers |= kSuper;
  if (keyboard[VK_CAPITAL] & 1) modifiers |= kCaps;
  return modifiers;
}

ComPtr<ITfRange> Selection(ITfContext* context, TfEditCookie cookie) {
  TF_SELECTION selected{};
  ULONG fetched = 0;
  ComPtr<ITfRange> range;
  if (SUCCEEDED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selected, &fetched)) && fetched)
    range.Attach(selected.range);
  return range;
}

void MoveSelection(ITfContext* context, ITfRange* range, TfEditCookie cookie,
                   LONG offset, bool at_end) {
  ComPtr<ITfRange> caret;
  if (FAILED(range->Clone(&caret))) return;
  if (FAILED(caret->Collapse(cookie, at_end ? TF_ANCHOR_END : TF_ANCHOR_START))) return;
  if (!at_end && offset > 0) {
    LONG moved = 0;
    if (FAILED(caret->ShiftEnd(cookie, offset, &moved, nullptr))) return;
    caret->Collapse(cookie, TF_ANCHOR_END);
  }
  const TF_SELECTION selection{caret.Get(), {TF_AE_NONE, FALSE}};
  context->SetSelection(cookie, 1, &selection);
}

// A failed insertion may already be queued by the editor. Only a replacement
// of existing inline preedit can be checked for a transient rejection.
std::optional<std::array<LONG, 3>> CommitExtent(ITfContext* context, TfEditCookie cookie,
                                                ITfRange* target) {
  ComPtr<ITfRange> end;
  ComPtr<ITfRangeACP> acp, edit;
  LONG position = 0, length = 0, start = 0, count = 0;
  if (FAILED(target->QueryInterface(IID_PPV_ARGS(&edit))) ||
      FAILED(edit->GetExtent(&start, &count)) || count <= 0 ||
      FAILED(context->GetEnd(cookie, &end)) || FAILED(end.As(&acp)) ||
      FAILED(acp->GetExtent(&position, &length))) return std::nullopt;
  return std::array<LONG, 3>{start, count, position};
}

bool ContainsPreedit(ITfRange* range, TfEditCookie cookie, const std::wstring& expected) {
  if (expected.empty()) return false;
  std::wstring current(expected.size() + 1, L'\0');
  ULONG read = 0;
  return SUCCEEDED(range->GetText(cookie, 0, current.data(), static_cast<ULONG>(current.size()), &read)) &&
      read == expected.size() && current.compare(0, read, expected) == 0;
}

HRESULT Insert(ITfContext* context, TfEditCookie cookie, const std::wstring& text) {
  ComPtr<ITfInsertAtSelection> insert;
  HRESULT result = context->QueryInterface(IID_PPV_ARGS(&insert));
  if (FAILED(result)) return result;
  ComPtr<ITfRange> range;
  result = insert->InsertTextAtSelection(cookie, 0, text.c_str(), static_cast<LONG>(text.size()), &range);
  if (SUCCEEDED(result) && range) MoveSelection(context, range.Get(), cookie, 0, true);
  return result;
}

class TextService final : public ITfTextInputProcessorEx,
                          public ITfThreadMgrEventSink,
                          public ITfThreadFocusSink,
                          public ITfActiveLanguageProfileNotifySink,
                          public ITfKeyEventSink,
                          public ITfCompositionSink,
                          public ITfDisplayAttributeProvider,
                          public ITfTextEditSink,
                          public ITfTextLayoutSink,
                          public ITfCompartmentEventSink {
 public:
  ~TextService() { StopFocusWarmup(); }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_ITfTextInputProcessor || iid == IID_ITfTextInputProcessorEx)
      *out = static_cast<ITfTextInputProcessorEx*>(this);
    else if (iid == IID_ITfThreadMgrEventSink) *out = static_cast<ITfThreadMgrEventSink*>(this);
    else if (iid == IID_ITfActiveLanguageProfileNotifySink)
      *out = static_cast<ITfActiveLanguageProfileNotifySink*>(this);
    else if (iid == IID_ITfThreadFocusSink) *out = static_cast<ITfThreadFocusSink*>(this);
    else if (iid == IID_ITfKeyEventSink) *out = static_cast<ITfKeyEventSink*>(this);
    else if (iid == IID_ITfCompositionSink) *out = static_cast<ITfCompositionSink*>(this);
    else if (iid == IID_ITfDisplayAttributeProvider) *out = static_cast<ITfDisplayAttributeProvider*>(this);
    else if (iid == IID_ITfTextEditSink) *out = static_cast<ITfTextEditSink*>(this);
    else if (iid == IID_ITfTextLayoutSink) *out = static_cast<ITfTextLayoutSink*>(this);
    else if (iid == IID_ITfCompartmentEventSink) *out = static_cast<ITfCompartmentEventSink*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }

  ULONG STDMETHODCALLTYPE AddRef() override { return lifetime_.Retain(); }
  ULONG STDMETHODCALLTYPE Release() override { return lifetime_.Release(this); }

  HRESULT STDMETHODCALLTYPE Activate(ITfThreadMgr* manager, TfClientId client) override {
    return ActivateEx(manager, client, 0);
  }

  HRESULT STDMETHODCALLTYPE ActivateEx(ITfThreadMgr* manager, TfClientId client, DWORD flags) override {
    if (!manager || client == TF_CLIENTID_NULL) return E_INVALIDARG;
    manager_ = manager;
    client_ = client;
    flags_ = flags;
    if (flags_ & TF_TMF_SECUREMODE) return S_OK;
    auto result = manager_.As(&keys_);
    if (SUCCEEDED(result)) result = keys_->AdviseKeyEventSink(client, this, TRUE);
    if (FAILED(result)) {
      Deactivate();
      return result;
    }
    advised_keys_ = true;
    manager_cookie_ = Advise(manager, IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink*>(this));
    focus_cookie_ = Advise(manager, IID_ITfThreadFocusSink, static_cast<ITfThreadFocusSink*>(this));
    profile_cookie_ = Advise(manager, IID_ITfActiveLanguageProfileNotifySink,
                             static_cast<ITfActiveLanguageProfileNotifySink*>(this));
    manager_.As(&ui_manager_);
    conversion_ = GetCompartment(manager, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION);
    conversion_cookie_ = Advise(conversion_.Get(), IID_ITfCompartmentEventSink, static_cast<ITfCompartmentEventSink*>(this));
    open_ = GetCompartment(manager, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE);
    SetCompartment(open_.Get(), 1);
    open_cookie_ = Advise(open_.Get(), IID_ITfCompartmentEventSink, static_cast<ITfCompartmentEventSink*>(this));
    ComPtr<ITfCategoryMgr> categories;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&categories))))
      categories->RegisterGUID(kPreedit, &attribute_);

    CreateNotifyWindow();
    manager_.As(&bar_manager_);
    if (bar_manager_) {
      button_.Attach(new (std::nothrow) ModeButton(
          [this] { SetMode(!ascii_); }, [this](POINT point) { return OpenTrayMenu(point); }));
      if (button_ && FAILED(bar_manager_->AddItem(button_.Get()))) button_.Reset();
    }
    ComPtr<ITfDocumentMgr> focused;
    manager_->GetFocus(&focused);
    // Some hosts recreate the TIP on a keyboard switch without OnActivated.
    BeginProfileActivation();
    FocusDocument(focused.Get());
    if (!token_) transport_.WakeIfMissing();
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Deactivate() override {
    activation_ready_ = false;
    Unadvise(manager_.Get(), profile_cookie_);
    StopFocusWarmup();
    FocusDocument(nullptr);
    ResetSession(Command::Close);
    if (notify_) {
      std::lock_guard<std::mutex> lock(notify_class);
      DestroyWindow(notify_);
      notify_ = nullptr;
      UnregisterClassW(kClientWindowClass, module_instance);
    }
    if (button_) {
      button_->Detach();
      bar_manager_->RemoveItem(button_.Get());
      button_.Reset();
    }
    bar_manager_.Reset();
    Unadvise(conversion_.Get(), conversion_cookie_);
    Unadvise(open_.Get(), open_cookie_);
    conversion_.Reset();
    open_.Reset();
    Unadvise(manager_.Get(), manager_cookie_);
    Unadvise(manager_.Get(), focus_cookie_);
    if (advised_keys_) keys_->UnadviseKeyEventSink(client_);
    advised_keys_ = false;
    keys_.Reset();
    manager_.Reset();
    ui_manager_.Reset();
    client_ = TF_CLIENTID_NULL;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* focus, ITfDocumentMgr*) override {
    FocusDocument(focus);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext*) override { return RefreshFocusedDocument(); }
  HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext*) override { return RefreshFocusedDocument(); }
  HRESULT STDMETHODCALLTYPE OnSetThreadFocus() override { return RefreshFocusedDocument(); }
  HRESULT STDMETHODCALLTYPE OnKillThreadFocus() override {
    shift_tap_.reset();
    if (!context_ && !detached_target_) ResetSession(Command::Blur);
    FocusDocument(nullptr);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnActivated(REFCLSID tip, REFGUID profile, BOOL active) override {
    if (tip != kTip || profile != kProfile || !advised_keys_) return S_OK;
    if (!active) {
      activation_ready_ = false;
      StopFocusWarmup();
      FocusDocument(nullptr);
      return S_OK;
    }
    BeginProfileActivation();
    return RefreshFocusedDocument();
  }

  HRESULT STDMETHODCALLTYPE OnSetFocus(BOOL focus) override {
    return focus ? RefreshFocusedDocument() : OnKillThreadFocus();
  }

  HRESULT STDMETHODCALLTYPE OnTestKeyDown(ITfContext* context, WPARAM key, LPARAM param, BOOL* eaten) override {
    return TestKey(context, key, param, false, eaten);
  }
  HRESULT STDMETHODCALLTYPE OnTestKeyUp(ITfContext* context, WPARAM key, LPARAM param, BOOL* eaten) override {
    return TestKey(context, key, param, true, eaten);
  }
  HRESULT STDMETHODCALLTYPE OnKeyDown(ITfContext* context, WPARAM key, LPARAM param, BOOL* eaten) override {
    return HandleKey(context, key, param, false, eaten);
  }
  HRESULT STDMETHODCALLTYPE OnKeyUp(ITfContext* context, WPARAM key, LPARAM param, BOOL* eaten) override {
    return HandleKey(context, key, param, true, eaten);
  }
  HRESULT STDMETHODCALLTYPE OnPreservedKey(ITfContext*, REFGUID, BOOL* eaten) override {
    if (!eaten) return E_POINTER;
    *eaten = FALSE;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie, ITfComposition* composition) override {
    if (composition == composition_.Get()) {
      composition_.Reset();
      ResetSession(Command::Clear);
      ResetInput();
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** out) override {
    return EnumInputAttributes(out);
  }
  HRESULT STDMETHODCALLTYPE GetDisplayAttributeInfo(REFGUID id, ITfDisplayAttributeInfo** out) override {
    return InputAttribute(id, out);
  }

  HRESULT STDMETHODCALLTYPE OnEndEdit(ITfContext* context, TfEditCookie cookie, ITfEditRecord* changes) override {
    BOOL changed = FALSE;
    if (context != context_.Get() || !changes ||
        FAILED(changes->GetSelectionStatus(&changed)) || !changed) return S_OK;
    QueueModeFollow();
    // Reading the host selection can re-enter TSF and detach this context.
    // Only cancel the spelling that was active on entry.
    const auto generation = generation_;
    const auto composition = composition_;
    auto range = popup_selection_;
    const bool popup = range != nullptr;
    if (!popup && (!composition || FAILED(composition->GetRange(&range)))) return S_OK;
    auto selection = Selection(context, cookie);
    if (!selection || !range || generation != generation_) return S_OK;
    LONG left = 0;
    LONG right = 0;
    if (SUCCEEDED(selection->CompareStart(cookie, range.Get(), TF_ANCHOR_START, &left)) &&
        SUCCEEDED(selection->CompareEnd(cookie, range.Get(), TF_ANCHOR_END, &right)) &&
        (popup ? (left != 0 || right != 0) : (left < 0 || right > 0)) &&
        generation == generation_ && context == context_.Get() &&
        (popup ? popup_selection_.Get() == range.Get() : composition_.Get() == composition.Get())) {
      ResetSession(Command::Clear);
      ResetInput();
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE OnLayoutChange(ITfContext* context, TfLayoutCode code, ITfContextView*) override {
    if (context != context_.Get()) return S_OK;
    if (code == TF_LC_CHANGE || code == TF_LC_CREATE) QueueModeFollow();
    if (!HasDocumentAnchor()) return S_OK;
    if (code == TF_LC_DESTROY) {
      panel_.Hide();
      SendPlacement({});
    }
    else if (code == TF_LC_CHANGE || code == TF_LC_CREATE)
      RequestEdit(context, client_, TF_ES_ASYNCDONTCARE | TF_ES_READ, [this, keep = ComPtr<ITfTextInputProcessorEx>(this),
                   current = ComPtr<ITfContext>(context)](TfEditCookie cookie) {
        if (current.Get() == context_.Get()) Place(current.Get(), cookie);
        return S_OK;
      });
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE OnChange(REFGUID id) override {
    if (changing_mode_ || !activation_ready_ || profile_pending_) return S_OK;
    LONG value = 0;
    if (id == GUID_COMPARTMENT_KEYBOARD_OPENCLOSE && ReadInteger(open_.Get(), value) && !value)
      SetCompartment(open_.Get(), 1);
    else if (id == GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION && ReadInteger(conversion_.Get(), value))
      SetMode((value & TF_CONVERSIONMODE_NATIVE) == 0);
    return S_OK;
  }

 private:
  bool TestContext(ITfContext* context) const {
    return manager_ && !(flags_ & TF_TMF_SECUREMODE) && !ContextDisabled(context);
  }

  HWND DetachedTarget(ITfContext* context) const {
    if (!manager_ || (flags_ & (TF_TMF_SECUREMODE | TF_TMF_UIELEMENTENABLEDONLY)))
      return nullptr;
    if (context) {
      LONG value = 0;
      if (ReadInteger(GetCompartment(context, GUID_COMPARTMENT_KEYBOARD_DISABLED).Get(), value) && value)
        return nullptr;
      if (!ReadInteger(GetCompartment(context, GUID_COMPARTMENT_EMPTYCONTEXT).Get(), value) || !value)
        return nullptr;
    }
    const auto foreground = GetForegroundWindow();
    if (!foreground || GetWindowThreadProcessId(foreground, nullptr) != GetCurrentThreadId())
      return nullptr;
    const auto focus = GetFocus();
    return focus ? focus : foreground;
  }

  Key EligibleKey(ITfContext* context, UINT vk, int symbol, int modifiers) const {
    if (!symbol) return {};
    if (TestContext(context)) return {symbol, modifiers};
    // A tap on Shift switches the mode only where text can be typed. On the
    // desktop, a list or another empty context there is no mode to change, so
    // the key stays with the application instead of being claimed.
    if (IsShiftKey(vk)) return {};
    const auto target = DetachedTarget(context);
    if (!target || (!(composing_ && detached_target_ == target) && (vk < 'A' || vk > 'Z')))
      return {};
    return {symbol, modifiers, target};
  }

  Key RouteKey(ITfContext* context, WPARAM word, LPARAM data, bool release, bool testing) {
    const auto vk = static_cast<UINT>(word);
    const bool shift_key = IsShiftKey(vk);
    const bool composing = composing_ && context == context_.Get();
    if (!shift_key && !release) shift_tap_.reset();
    // ASCII mode is native keyboard input. In particular, do not claim the
    // preview and then try to give the key back after an edit-session request.
    if (!activation_ready_ || (ascii_ && !shift_key)) return {};
    if (word >= 256 || (!shift_key && release && !composing)) return {};
    // Plain letter releases have no action in the bundled schema. Avoid a
    // second write lock, engine snapshot and popup redraw for each letter.
    // Shift, Backspace and keypad bindings still receive their releases.
    if (release && vk >= 'A' && vk <= 'Z') return {};

    BYTE keyboard[256]{};
    if (!GetKeyboardState(keyboard)) {
      shift_tap_.reset();
      return {};
    }
    const int modifiers = KeyModifiers(keyboard, data, release);
    if (shift_key) {
      const int symbol = KeySymbol(vk, data, keyboard);
      const auto opposite = symbol == XK_Shift_L ? VK_RSHIFT : VK_LSHIFT;
      const bool chord = (modifiers & (kControl | kAlt | kSuper)) ||
          (keyboard[opposite] & 0x80);
      if (!release) {
        // TSF may only deliver the preview for a key we leave to the app.
        // Record the press here and send Shift to Rime only for a real tap.
        if (chord) shift_tap_.reset();
        else if (!(data & kPreviousKeyState))
          shift_tap_ = ShiftTap{context, symbol, GetTickCount64()};
        return {};
      }
      const bool tap = !chord && shift_tap_ && shift_tap_->context == context &&
          shift_tap_->symbol == symbol && GetTickCount64() - shift_tap_->started < kShiftTapTimeout;
      if (!testing || !tap) shift_tap_.reset();
      return tap ? EligibleKey(context, vk, symbol, modifiers) : Key{};
    }

    // Leave key-up with the app even if the shortcut's modifier was released first.
    const bool host_key = PassToHost(vk, modifiers, composing) ||
        (shortcut_keys_[vk] && (release || (data & kPreviousKeyState)));
    if (!release) shortcut_keys_.set(vk, host_key);
    if (host_key) return {};
    return EligibleKey(context, vk, KeySymbol(vk, data, keyboard), modifiers);
  }

  HRESULT TestKey(ITfContext* context, WPARAM key, LPARAM param, bool release, BOOL* eaten) {
    if (!eaten) return E_POINTER;
    *eaten = RouteKey(context, key, param, release, true).symbol != 0;
    return S_OK;
  }

  HRESULT HandleKey(ITfContext* context, WPARAM word, LPARAM data, bool release, BOOL* eaten) {
    if (!eaten) return E_POINTER;
    *eaten = FALSE;
    const auto key = RouteKey(context, word, data, release, false);
    if (!key.symbol) return S_OK;
    if (context != context_.Get() || (detached_target_ && detached_target_ != key.detached_target))
      AttachContext(context);
    if (StageStartupKey(context, key, eaten)) return S_OK;
    if (!EnsureSession()) {
      if (!startup_keys_.empty()) ScheduleStartupFlush();
      return S_OK;
    }
    if (token_) StopFocusWarmup();
    const bool shift = key.symbol == XK_Shift_L || key.symbol == XK_Shift_R;
    if (key.detached_target || (shift && !composing_)) {
      State state;
      // A mode change with no active composition does not need a text write lock.
      if (!SendKey(key, shift, state)) return S_OK;
      if (key.detached_target) AcceptDetached(key.detached_target, state);
      else UpdateMode(state.ascii);
      *eaten = state.handled;
      return S_OK;
    }
    // Only consume the key if TSF grants a synchronous write session.
    RequestEdit(context, client_, TF_ES_SYNC | TF_ES_READWRITE,
        [this, context, key, shift, eaten, generation = generation_](TfEditCookie cookie) {
          if (context != context_.Get() || generation != generation_) return S_OK;
          State state;
          if (!ApplyStartupKeys(context, cookie) || generation != generation_) return S_OK;
          if (!SendKey(key, shift, state, cookie)) return S_OK;
          return Accept(context, cookie, std::move(state), eaten);
        });
    return S_OK;
  }

  // A cold start can outlive the first several keystrokes. Keep unsent
  // spelling local to this focus generation, never in the transport queue.
  bool StageStartupKey(ITfContext* context, Key key, BOOL* eaten) {
    if (token_ || !warmup_wait_ || !context || key.detached_target ||
        WaitForSingleObject(warmup_event_, 0) != WAIT_TIMEOUT) return false;
    const bool shift = key.symbol == XK_Shift_L || key.symbol == XK_Shift_R;
    if ((key.modifiers & kRelease) && !shift) return true;
    const bool letter = !key.modifiers && key.symbol >= 'a' && key.symbol <= 'z';
    if (startup_keys_.empty()) {
      if (composing_) return false;
      if (shift) {
        profile_pending_ = true;
        UpdateMode(!ascii_);
        *eaten = TRUE;
        return true;
      }
      if (!letter || ascii_) return false;
    }

    RequestEdit(context, client_, TF_ES_SYNC | TF_ES_READWRITE,
        [this, context, key, shift, eaten, generation = generation_](TfEditCookie cookie) {
          if (generation != generation_ || context != context_.Get()) return S_OK;
          if (!startup_keys_.empty() && !CheckStartupAnchor(context, cookie)) return S_OK;
          const bool back = key.symbol == XK_BackSpace;
          const bool cancel = key.symbol == XK_Escape || (back && (key.modifiers & kControl));
          const bool enter = key.symbol == XK_Return || key.symbol == XK_KP_Enter;
          const bool printable = !key.modifiers && key.symbol >= 32 && key.symbol <= 126 &&
                                 startup_keys_.size() < kSnapshotBytes;
          if (cancel || (!back && !printable)) {
            // Match commit_code on Shift. Leave other navigation keys to the
            // editor after releasing the pending text at its original caret.
            State result;
            result.handled = cancel || enter || shift;
            result.ascii = shift;
            if (shift) profile_pending_ = true;
            auto raw = std::exchange(startup_keys_, {});
            if (!cancel) result.commit = std::move(raw);
            return Accept(context, cookie, std::move(result), eaten);
          }
          auto spelling = startup_keys_;
          if (back) {
            if (spelling.empty()) return S_OK;
            spelling.pop_back();
          } else {
            spelling.push_back(static_cast<wchar_t>(key.symbol));
          }
          State preview;
          preview.composing = !spelling.empty();
          preview.preedit = spelling;
          preview.caret = static_cast<uint32_t>(spelling.size());
          const auto result = ApplyComposition(context, cookie, preview);
          if (FAILED(result) || generation != generation_) return result;
          if (startup_keys_.empty() && warmup_wait_) {
            // A missing host releases literal text. Normal completion is
            // signalled by the same readiness event as focus warmup.
            LARGE_INTEGER limit{};
            limit.QuadPart = -8LL * 1000 * 10000;
            FILETIME deadline{limit.LowPart, static_cast<DWORD>(limit.HighPart)};
            SetThreadpoolWait(warmup_wait_, warmup_event_, &deadline);
          }
          startup_keys_ = std::move(spelling);
          preedit_ = std::move(preview.preedit);
          composing_ = preview.composing;
          *eaten = TRUE;
          return S_OK;
        });
    return true;
  }

  bool CheckStartupAnchor(ITfContext* context, TfEditCookie cookie) {
    const auto generation = generation_;
    const auto composition = composition_;
    auto range = popup_selection_;
    const auto selection = Selection(context, cookie);
    LONG left = 0, right = 0;
    const bool matches = selection && TestContext(context) &&
        (range || (composition && SUCCEEDED(composition->GetRange(&range)) &&
                   ContainsPreedit(range.Get(), cookie, preedit_))) &&
        SUCCEEDED(selection->CompareStart(cookie, range.Get(),
            composition ? TF_ANCHOR_END : TF_ANCHOR_START, &left)) && left == 0 &&
        SUCCEEDED(selection->CompareEnd(cookie, range.Get(), TF_ANCHOR_END, &right)) && right == 0;
    if (generation != generation_ || context != context_.Get()) return false;
    if (!matches) ResetInput(cookie);
    return matches;
  }

  void ScheduleStartupFlush() {
    auto flush = [this, keep = ComPtr<ITfTextInputProcessorEx>(this), current = context_,
                  generation = generation_](TfEditCookie cookie) {
      if (generation == generation_ && current.Get() == context_.Get())
        ApplyStartupKeys(current.Get(), cookie);
      return S_OK;
    };
    const auto result = RequestEdit(context_.Get(), client_, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, flush);
    // A busy editor can decline an immediate lock. Request one deferred
    // grant, without waiting on the editor thread or retrying an insertion.
    if (FAILED(result) && !startup_keys_.empty())
      RequestEdit(context_.Get(), client_, TF_ES_ASYNC | TF_ES_READWRITE, std::move(flush));
  }

  bool ApplyStartupKeys(ITfContext* context, TfEditCookie cookie) {
    if (startup_keys_.empty()) return true;
    if (!CheckStartupAnchor(context, cookie)) return false;
    const auto generation = generation_;
    auto pending = std::exchange(startup_keys_, {});
    // Only the editor thread owns these keys. Keep completed words in order
    // and expose one document change even if a slow host spans several words.
    std::wstring committed;
    size_t unconfirmed = 0;
    const int feedback = (flags_ & TF_TMF_UIELEMENTENABLEDONLY) || !show_popup_;
    State state;
    for (size_t i = 0; i < pending.size(); ++i) {
      state = {};
      if (!token_ || profile_pending_ ||
          SendOnce(Command::Key, {pending[i], 0, feedback}, state) != CallResult::Success) {
        if (generation != generation_) return false;
        // Never replay a dispatched key in another session. This document
        // has not seen the unconfirmed suffix, so return it as literal text.
        ResetSession(Command::Clear);
        if (generation != generation_) return false;
        state = {};
        committed.append(pending, unconfirmed);
        break;
      }
      if (generation != generation_) return false;
      if (!state.handled && !state.composing && state.commit.empty())
        state.commit.push_back(pending[i]);
      if (!state.commit.empty()) {
        committed += state.commit;
        unconfirmed = i + 1;
      }
    }
    state.commit = std::move(committed);
    return SUCCEEDED(Accept(context, cookie, std::move(state))) && generation == generation_;
  }

  bool SendKey(Key key, bool shift, State& state, std::optional<TfEditCookie> cookie = {}) {
    int feedback = (flags_ & TF_TMF_UIELEMENTENABLEDONLY) || !show_popup_;
    std::array<int32_t, 6> args{key.symbol, key.modifiers, feedback};
    if (shift) {
      if (!feedback && !key.detached_target) AddModeCaret(args, 2, cookie);
      auto press = args;
      press[1] = (key.modifiers & ~kRelease) | kShift;
      if (!SendInput(Command::Key, press, state, cookie)) return false;
    }
    if (!SendInput(Command::Key, args, state, cookie)) return false;
    if (shift && !feedback && !key.detached_target && state.ascii != ascii_)
      TrackModeTip(args, 2);
    if (state.input_revision) {
      if (!cookie || !state.composing || !state.commit.empty()) state.snapshot.clear();
      spelling_.clear();
      return true;
    }
    // Keep only a verified, uncommitted sequence. Never infer raw keys from
    // formatted annotations, selected Chinese text or prior commits.
    if (!cookie || !state.composing || !state.commit.empty() ||
        (!state.handled && !(key.modifiers & kRelease))) {
      spelling_.clear();
    } else if (!(key.modifiers & kRelease)) {
      if (key.symbol >= 'a' && key.symbol <= 'z' && spelling_.size() < kLegacySpellingBytes)
        spelling_.push_back(static_cast<char>(key.symbol));
      else if (key.symbol == XK_BackSpace && !spelling_.empty())
        spelling_.pop_back();
      else
        spelling_.clear();
    }
    if (!MatchesSpelling(state)) spelling_.clear();
    return true;
  }

  bool MatchesSpelling(const State& state) const {
    if (spelling_.empty() || state.caret != state.preedit.size()) return false;
    size_t index = 0;
    for (auto ch : state.preedit) {
      if (ch == L'\'' || ch == L' ') continue;
      if (index == spelling_.size() || ch != spelling_[index++]) return false;
    }
    return index == spelling_.size();
  }

  bool RestoreSpelling() {
    if (!snapshot_.empty()) {
      const auto generation = generation_;
      const auto token = token_;
      const auto snapshot = snapshot_;
      State restored;
      for (size_t offset = 0; offset < snapshot.size(); offset += kChunkBytes) {
        const auto length = (std::min)(kChunkBytes, snapshot.size() - offset);
        std::array<int32_t, 6> words{};
        for (size_t i = 0; i < length; ++i) {
          const auto ch = snapshot[offset + i];
          if (ch < 32 || ch > 126) return false;
          words[i / 4] |= static_cast<int32_t>(ch) << (8 * (i % 4));
        }
        words[4] = static_cast<int32_t>(offset | (length << 16));
        if (offset + length == snapshot.size()) words[4] |= kLastChunk;
        if (Call(Command::RestoreChunk, words, restored) != CallResult::Success ||
            generation != generation_ || token != token_ || !restored.handled ||
            !restored.commit.empty()) return false;
      }
      return restored.composing && restored.snapshot == snapshot &&
             restored.preedit == preedit_;
    }
    std::array<int32_t, 6> words{};
    for (size_t i = 0; i < spelling_.size(); ++i)
      words[i / 4] |= static_cast<int32_t>(spelling_[i]) << (8 * (i % 4));
    State restored;
    return Call(Command::RestoreSpelling, words, restored) == CallResult::Success &&
        restored.handled && restored.commit.empty() && restored.composing &&
        restored.preedit == preedit_ && MatchesSpelling(restored);
  }

  void TrackModeTip(const std::array<int32_t, 6>& args, size_t flags) {
    mode_follow_until_ = GetTickCount64() + kModeTipDuration;
    last_tip_.reset();
    if (args[flags] & kModeTipAtCaret) last_tip_ = POINT{args[3], args[4]};
  }

  // Collapse bursts of TSF selection/layout changes into one read after the
  // editor releases its write lock. Never poll or refresh the hide deadline.
  void QueueModeFollow() {
    if (!mode_read_pending_ && notify_ && GetTickCount64() < mode_follow_until_)
      mode_read_pending_ = PostMessageW(notify_, kFollowModeTip, 0, 0) != FALSE;
  }

  void FollowModeTip() {
    mode_read_pending_ = false;
    if (!token_ || !context_ || GetTickCount64() >= mode_follow_until_) return;
    RequestEdit(context_.Get(), client_, TF_ES_SYNC | TF_ES_READ, [this](TfEditCookie cookie) {
      const auto caret = LocateCaret(context_.Get(), cookie);
      if (!caret || (last_tip_ && last_tip_->x == caret->left && last_tip_->y == caret->bottom))
        return S_OK;
      State reply;
      Request request{kProtocolVersion, Command::MoveModeTip, token_, {caret->left, caret->bottom}};
      if (transport_.Call(request, reply, false, nullptr, 12) && reply.session == token_)
        last_tip_ = POINT{caret->left, caret->bottom};
      return S_OK;
    });
  }

  void AddModeCaret(std::array<int32_t, 6>& args, size_t flag_slot,
                    std::optional<TfEditCookie> cookie = {}) {
    if (!TestContext(context_.Get())) return;
    std::optional<RECT> caret;
    if (cookie) {
      caret = LocateCaret(context_.Get(), cookie);
    } else {
      RequestEdit(context_.Get(), client_, TF_ES_SYNC | TF_ES_READ,
          [this, &caret](TfEditCookie read) {
            caret = LocateCaret(context_.Get(), read);
            return S_OK;
          });
      if (!caret) caret = LocateCaret(context_.Get(), {});
    }
    if (caret) {
      args[flag_slot] |= kModeTipAtCaret;
      args[3] = caret->left;
      args[4] = caret->bottom;
    }
  }

  HRESULT Accept(ITfContext* context, TfEditCookie cookie, State state, BOOL* eaten = nullptr) {
    if (eaten) *eaten = state.handled;
    if (state.input_revision) {
      // The request id is also the commit token. Reserve it before calling
      // into the editor, which can re-enter TSF during an insertion.
      if (state.session != token_ || state.input_revision <= applied_revision_) return S_OK;
      applied_revision_ = state.input_revision;
    }
    const bool committed = !state.commit.empty();
    if (committed) {
      const auto generation = generation_;
      // In popup mode the editor sees one insertion, never a composing range
      // that can expand over already committed text during a layout refresh.
      popup_selection_.Reset();
      const auto written = composition_ ? EndComposition(context, cookie, state.commit)
                                        : Insert(context, cookie, state.commit);
      if (FAILED(written)) {
        if (generation == generation_) {
          auto unfinished = std::move(composition_);
          if (unfinished) unfinished->EndComposition(cookie);
          ResetSession(Command::Clear);
          ResetInput(cookie);
        }
        return written;
      }
      if (generation != generation_) return S_OK;
    }

    const auto generation = generation_;
    if (state.input_revision && state.input_revision != applied_revision_) return S_OK;
    const auto applied = ApplyComposition(context, cookie, state);
    if (generation != generation_ || context != context_.Get() ||
        (state.input_revision && state.input_revision != applied_revision_)) return S_OK;
    if (FAILED(applied)) {
      if (eaten && !committed) *eaten = FALSE;
      ResetSession(Command::Clear);
      ResetInput(cookie);
      return applied;
    }
    composing_ = state.composing;
    snapshot_ = state.composing && !committed ? state.snapshot : std::wstring();
    UpdateMode(state.ascii);
    preedit_ = state.preedit;
    if (RequiresInlineComposition()) panel_.Update(state);
    UpdateElements(context, state);
    if (HasDocumentAnchor() && context == context_.Get()) Place(context, cookie);
    return S_OK;
  }

  bool HasDocumentAnchor() const { return popup_selection_ || composition_; }

  HRESULT ApplyComposition(ITfContext* context, TfEditCookie cookie, const State& state) {
    if (!state.composing) {
      popup_selection_.Reset();
      return composition_ ? EndComposition(context, cookie, L"") : S_OK;
    }
    // Keep the input mode stable until the spelling ends. A floating panel
    // needs only the original selection for cancellation on caret movement.
    if (popup_selection_) return S_OK;
    const bool inline_text = state.inline_preedit || (flags_ & TF_TMF_UIELEMENTENABLEDONLY) ||
        RequiresInlineComposition();
    const auto generation = generation_;
    if (!composition_ && !inline_text) {
      auto selection = Selection(context, cookie);
      if (!selection) return E_FAIL;
      if (generation == generation_) popup_selection_ = std::move(selection);
      return S_OK;
    }
    if (!composition_) {
      const auto result = BeginComposition(context, cookie);
      if (FAILED(result) || generation != generation_) return result;
    }
    ComPtr<ITfRange> range;
    HRESULT result = composition_->GetRange(&range);
    if (FAILED(result)) return result;
    result = range->SetText(cookie, 0, state.preedit.c_str(), static_cast<LONG>(state.preedit.size()));
    if (FAILED(result) || generation != generation_) return result;
    if (attribute_ != TF_INVALID_GUIDATOM) {
      ComPtr<ITfProperty> attr;
      if (SUCCEEDED(context->GetProperty(GUID_PROP_ATTRIBUTE, &attr))) {
        VARIANT value{};
        value.vt = VT_I4;
        value.lVal = static_cast<LONG>(attribute_);
        attr->SetValue(cookie, range.Get(), &value);
      }
    }
    MoveSelection(context, range.Get(), cookie, static_cast<LONG>(state.caret), false);
    return S_OK;
  }

  HRESULT BeginComposition(ITfContext* context, TfEditCookie cookie) {
    ComPtr<ITfInsertAtSelection> insert;
    ComPtr<ITfContextComposition> owner;
    ComPtr<ITfRange> range;
    HRESULT result = context->QueryInterface(IID_PPV_ARGS(&insert));
    if (SUCCEEDED(result)) result = context->QueryInterface(IID_PPV_ARGS(&owner));
    if (SUCCEEDED(result)) result = insert->InsertTextAtSelection(cookie, TF_IAS_QUERYONLY, nullptr, 0, &range);
    if (SUCCEEDED(result)) result = owner->StartComposition(cookie, range.Get(), this, &composition_);
    return SUCCEEDED(result) && !composition_ ? E_FAIL : result;
  }

  HRESULT EndComposition(ITfContext* context, TfEditCookie cookie, const std::wstring& text) {
    auto composition = composition_;
    ComPtr<ITfRange> range;
    const auto generation = generation_;
    const auto result = composition->GetRange(&range);
    if (FAILED(result)) return result;
    const auto size = static_cast<LONG>(text.size());
    const auto before = size ? CommitExtent(context, cookie, range.Get()) : std::nullopt;
    ClearPreeditAttribute(context, cookie, range.Get());
    if (generation != generation_ || composition_.Get() != composition.Get()) return S_OK;
    HRESULT written = range->SetText(cookie, 0, text.c_str(), size);
    // Never carry a failed commit into another key or a new selection.
    if (FAILED(written) && before && (*before)[1] != size &&
        CommitExtent(context, cookie, range.Get()) == before &&
        ContainsPreedit(range.Get(), cookie, preedit_) &&
        generation == generation_ && composition_.Get() == composition.Get() && context == context_.Get())
      written = range->SetText(cookie, 0, text.c_str(), size);
    if (FAILED(written)) return written;
    if (generation != generation_ || composition_.Get() != composition.Get()) return S_OK;

    composition_.Reset();
    MoveSelection(context, range.Get(), cookie, 0, true);
    // At this point the text is already submitted, even if ending the composition fails.
    composition->EndComposition(cookie);
    return S_OK;
  }

  static void ClearPreeditAttribute(ITfContext* context, TfEditCookie cookie, ITfRange* range) {
    ComPtr<ITfProperty> attr;
    if (SUCCEEDED(context->GetProperty(GUID_PROP_ATTRIBUTE, &attr))) attr->Clear(cookie, range);
  }

  void CancelComposition(std::optional<TfEditCookie> cookie) {
    popup_selection_.Reset();
    if (!composition_ || !context_) return;
    auto cancel = [composition = std::move(composition_), expected = std::move(preedit_),
                   context = context_](TfEditCookie edit) {
      ComPtr<ITfRange> range;
      if (SUCCEEDED(composition->GetRange(&range))) {
        ClearPreeditAttribute(context.Get(), edit, range.Get());
        if (ContainsPreedit(range.Get(), edit, expected)) range->SetText(edit, 0, L"", 0);
      }
      return composition->EndComposition(edit);
    };
    if (cookie) cancel(*cookie);
    else RequestEdit(context_.Get(), client_, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, std::move(cancel));
  }

  bool RequiresInlineComposition() const {
    const auto foreground = GetForegroundWindow();
    if (!foreground || GetWindowThreadProcessId(foreground, nullptr) != GetCurrentThreadId())
      return false;
    wchar_t type[64]{};
    GetClassNameW(foreground, type, 64);
    return (flags_ & TF_TMF_IMMERSIVEMODE) || !wcscmp(type, L"Windows.UI.Core.CoreWindow");
  }

  void Place(ITfContext* context, TfEditCookie cookie) {
    if (!HasDocumentAnchor() || !show_popup_ || (flags_ & TF_TMF_UIELEMENTENABLEDONLY)) {
      panel_.Hide();
      SendPlacement({});
      return;
    }
    HWND owner = nullptr;
    if (const auto caret = LocateCaret(context, cookie, &owner)) {
      if (RequiresInlineComposition() && panel_.Show(notify_, *caret)) {
        SendPlacement({});
        return;
      }
      panel_.Hide();
      SendPlacement(caret, RequiresInlineComposition() ? kInlinePlacement : 0);
    }
    else if (owner)
      PlaceOnMonitor(owner);
    else
      SendPlacement({});
  }

  std::optional<RECT> LocateCaret(ITfContext* context, std::optional<TfEditCookie> cookie,
                                  HWND* monitor_owner = nullptr) {
    ComPtr<ITfContextView> view;
    context->GetActiveView(&view);
    HWND view_window = nullptr;
    if (view) view->GetWnd(&view_window);
    const auto root = view_window ? GetAncestor(view_window, GA_ROOT) : nullptr;
    if (root && IsIconic(root)) return {};
    RECT view_bounds{};
    if (!view || FAILED(view->GetScreenExt(&view_bounds)) || IsRectEmpty(&view_bounds)) {
      view_bounds = {};
      if (root) GetWindowRect(root, &view_bounds);
    }

    TF_SELECTION selected{};
    ULONG fetched = 0;
    RECT bounds{};
    if (view && cookie && SUCCEEDED(context->GetSelection(*cookie, TF_DEFAULT_SELECTION, 1, &selected, &fetched)) && fetched) {
      ComPtr<ITfRange> caret;
      caret.Attach(selected.range);
      caret->Collapse(*cookie, selected.style.ase == TF_AE_START ? TF_ANCHOR_START : TF_ANCHOR_END);
      BOOL clipped = FALSE;
      if (SUCCEEDED(view->GetTextExt(*cookie, caret.Get(), &bounds, &clipped)) && !clipped &&
          input_host::RectTouchesMonitor(bounds) && !input_host::PlaceholderExtent(bounds, view_bounds))
        return bounds;
    }

    const auto foreground = GetForegroundWindow();
    const bool owns_foreground = foreground && (root ? root == GetAncestor(foreground, GA_ROOT) :
        GetWindowThreadProcessId(foreground, nullptr) == GetCurrentThreadId());
    if (owns_foreground) {
      if (input_host::GetForegroundCaretRect(foreground, 20, bounds) &&
          !input_host::PlaceholderExtent(bounds, view_bounds))
        return bounds;
      if (monitor_owner) *monitor_owner = view_window ? view_window : foreground;
    }
    return {};
  }

  void PlaceOnMonitor(HWND target, bool detached = false) {
    MONITORINFO monitor{sizeof(monitor)};
    if (GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &monitor))
      SendPlacement(input_host::LowerCenterAnchor(monitor.rcWork),
          kCenterPlacement | (detached ? kDetachedPlacement : 0));
    else
      SendPlacement({});
  }

  void AcceptDetached(HWND target, const State& state) {
    // With no editor, a candidate may end the session but has nowhere to insert text.
    snapshot_.clear();
    composing_ = state.composing;
    detached_target_ = composing_ ? target : nullptr;
    UpdateMode(state.ascii);
    if (detached_target_) PlaceOnMonitor(target, true);
    else SendPlacement({});
  }

  void SendPlacement(const std::optional<RECT>& bounds, int32_t flags = 0) {
    if (!bounds && !last_placement_) return;
    std::array<int32_t, 6> placement{};
    if (bounds) placement = {bounds->left, bounds->top, bounds->right, bounds->bottom,
        kVisiblePlacement | flags};
    if (last_placement_ && *last_placement_ == placement) return;
    State state;
    if (Call(Command::Place, placement, state) == CallResult::Success) last_placement_ = placement;
  }

  void UpdateElements(ITfContext* context, const State& state) {
    if (!ui_manager_ || state.candidates.empty()) { EndElements(); return; }
    if (!element_) {
      element_.Attach(new (std::nothrow) CandidateElement([this](Command command, int value, uint32_t revision) {
        CandidateAction(command, value, revision);
      }));
      if (!element_) return;
      element_->Update(context, state);
      BOOL popup = TRUE;
      if (SUCCEEDED(ui_manager_->BeginUIElement(element_.Get(), &popup, &element_id_))) {
        show_popup_ = popup != FALSE;
        element_->Show(popup);
      } else EndElements();
    } else {
      if (element_->Update(context, state)) ui_manager_->UpdateUIElement(element_id_);
      show_popup_ = element_->Visible();
    }
  }

  void EndElements() {
    panel_.Hide();
    if (element_) element_->Detach();
    if (ui_manager_ && element_id_ != kNoElement) ui_manager_->EndUIElement(element_id_);
    element_id_ = kNoElement;
    element_.Reset();
    show_popup_ = true;
  }

  void CandidateAction(Command command, int value, uint32_t revision) {
    if (revision && token_ && detached_target_) {
      if (detached_target_ != DetachedTarget(context_.Get())) {
        ResetSession(Command::Clear);
        ResetInput();
        return;
      }
      State state;
      if (SendCandidate(command, value, revision, state) == CallResult::Success && state.handled)
        AcceptDetached(detached_target_, state);
      return;
    }
    if (!revision || !token_ || !TestContext(context_.Get())) return;
    RequestEdit(context_.Get(), client_, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE,
        [this, keep = ComPtr<ITfTextInputProcessorEx>(this), current = context_,
         generation = generation_, token = token_, command, value, revision](TfEditCookie cookie) {
          if (generation != generation_ || token != token_ || current.Get() != context_.Get()) return S_OK;
          State state;
          if (SendCandidate(command, value, revision, state) != CallResult::Success) {
            token_ = 0;
            ResetInput(cookie);
            return S_OK;
          }
          if (state.handled && command != Command::Highlight) spelling_.clear();
          if (state.handled && command == Command::Clear && value == 1)
            state.commit = preedit_;
          return state.handled ? Accept(current.Get(), cookie, std::move(state)) : S_OK;
        });
  }

  void FocusDocument(ITfDocumentMgr* document) {
    ComPtr<ITfContext> context;
    if (document) document->GetTop(&context);
    AttachContext(context.Get());
  }

  HRESULT RefreshFocusedDocument() {
    ComPtr<ITfDocumentMgr> document;
    if (manager_) manager_->GetFocus(&document);
    FocusDocument(document.Get());
    return S_OK;
  }

  void BeginProfileActivation() {
    activation_ready_ = true;
    profile_pending_ = true;
    mode_initialized_ = false;
    // The preview of the first letter must reach HandleKey even during cold start.
    ascii_ = false;
    shift_tap_.reset();
    shortcut_keys_.reset();
  }

  void AttachContext(ITfContext* context) {
    if (context == context_.Get() && !detached_target_) {
      if ((!token_ || profile_pending_) && !warmup_wait_ && TestContext(context)) StartFocusWarmup();
      return;
    }
    StopFocusWarmup();
    mode_follow_until_ = 0;
    ResetInput();
    Unadvise(context_.Get(), edit_cookie_);
    Unadvise(context_.Get(), layout_cookie_);
    ResetSession(Command::Blur);
    context_ = context;
    if (TestContext(context)) {
      edit_cookie_ = Advise(context, IID_ITfTextEditSink, static_cast<ITfTextEditSink*>(this));
      layout_cookie_ = Advise(context, IID_ITfTextLayoutSink, static_cast<ITfTextLayoutSink*>(this));
      StartFocusWarmup();
    }
  }

  void StartFocusWarmup() {
    if (!activation_ready_) return;
    if (WarmFocusedSession() || !notify_) return;
    StopFocusWarmup();
    warmup_event_ = transport_.ReadyEvent();
    if (warmup_event_) {
      warmup_notice_ = {notify_, ++warmup_id_};
      warmup_wait_ = CreateThreadpoolWait(OnReady, &warmup_notice_, nullptr);
      if (warmup_wait_) SetThreadpoolWait(warmup_wait_, warmup_event_, nullptr);
      else StopFocusWarmup();
    }
    transport_.WakeIfMissing();
  }

  struct ReadyNotice { HWND window; WPARAM id; };

  static void CALLBACK OnReady(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) {
    const auto& notice = *static_cast<ReadyNotice*>(context);
    PostMessageW(notice.window, kTransportReady, notice.id, 0);
  }

  bool WarmFocusedSession() {
    if (!EnsureSession(false, kFocusProbeTimeout)) return false;
    State state;
    if (Call(Command::Focus, {}, state, kFocusProbeTimeout) != CallResult::Success) return false;
    UpdateMode(state.ascii);
    return true;
  }

  void StopFocusWarmup() {
    if (warmup_wait_) {
      SetThreadpoolWait(warmup_wait_, nullptr, nullptr);
      WaitForThreadpoolWaitCallbacks(warmup_wait_, TRUE);
      CloseThreadpoolWait(std::exchange(warmup_wait_, nullptr));
    }
    if (warmup_event_) CloseHandle(std::exchange(warmup_event_, nullptr));
  }

  void TransportReady(WPARAM id) {
    if (!warmup_wait_ || id != warmup_id_) return;
    StopFocusWarmup();
    if (!activation_ready_ || detached_target_ || !TestContext(context_.Get())) {
      if (!startup_keys_.empty()) ResetInput();
      return;
    }
    if (startup_keys_.empty()) {
      if (!composing_) WarmFocusedSession();
      return;
    }
    const auto generation = generation_;
    EnsureSession(false);
    if (generation == generation_) ScheduleStartupFlush();
  }

  void SetMode(bool ascii) {
    State state;
    const bool feedback = !(flags_ & TF_TMF_UIELEMENTENABLEDONLY) && show_popup_;
    std::array<int32_t, 6> args{ascii ? 1 : 0, feedback ? 1 : 0};
    if (feedback) AddModeCaret(args, 1);
    if (!SendInput(Command::SetAscii, args, state)) return;
    if (feedback && state.ascii != ascii_) TrackModeTip(args, 1);
    if (state.ascii && !ascii_) ResetInput();
    UpdateMode(state.ascii);
  }

  void ResetInput(std::optional<TfEditCookie> cookie = {}) {
    ++generation_;
    startup_keys_.clear();
    snapshot_.clear();
    shift_tap_.reset();
    composing_ = false;
    detached_target_ = nullptr;
    spelling_.clear();
    CancelComposition(cookie);
    preedit_.clear();
    last_placement_.reset();
    EndElements();
  }

  void UpdateMode(bool ascii) {
    if (ascii_ == ascii && mode_initialized_) return;
    ascii_ = ascii;
    mode_initialized_ = true;
    if (button_) button_->Update(ascii);
    LONG conversion = 0;
    ReadInteger(conversion_.Get(), conversion);
    SetCompartment(conversion_.Get(), ascii ? (conversion & ~TF_CONVERSIONMODE_NATIVE) :
                                             (conversion | TF_CONVERSIONMODE_NATIVE));
    SetCompartment(open_.Get(), 1);
  }

  void SetCompartment(ITfCompartment* owner, LONG value) {
    if (!owner) return;
    VARIANT data{};
    data.vt = VT_I4;
    data.lVal = value;
    changing_mode_ = true;
    owner->SetValue(client_, &data);
    changing_mode_ = false;
  }

  bool OpenTrayMenu(POINT point) {
    const uint64_t window = reinterpret_cast<uintptr_t>(notify_);
    Request request{kProtocolVersion, Command::OpenTrayMenu, 0,
        {point.x, point.y, static_cast<int32_t>(window), static_cast<int32_t>(window >> 32)}};
    State reply;
    return window && transport_.Call(request, reply, true) && reply.handled;
  }

  bool EnsureSession(bool wake_host = true, DWORD timeout_override = 0) {
    if (token_ && !profile_pending_) return true;
    const bool desired_ascii = ascii_;
    const std::array<int32_t, 6> mode{desired_ascii ? 1 : 0};
    State state;
    if (token_) {
      // A retained session can disagree with the language bar. Reset the
      // shared Rime mode before opening the key path, including after restart.
      const auto result = Call(Command::SetAscii, mode, state, timeout_override);
      if (result != CallResult::Success && result != CallResult::SessionRejected) return false;
      if (result == CallResult::Success && (!state.handled || state.ascii != desired_ascii)) return false;
    }
    if (!token_) {
      Request request;
      const uint64_t window = reinterpret_cast<uintptr_t>(notify_);
      request.args[0] = static_cast<int32_t>(window);
      request.args[1] = static_cast<int32_t>(window >> 32);
      if (!transport_.Call(request, state, wake_host, nullptr, timeout_override) || !state.session)
        return false;
      token_ = state.session;
      if (profile_pending_ && state.ascii != desired_ascii &&
          (Call(Command::SetAscii, mode, state, timeout_override) != CallResult::Success ||
           !state.handled || state.ascii != desired_ascii)) return false;
    }
    profile_pending_ = false;
    UpdateMode(state.ascii);
    return true;
  }

  CallResult Call(Command command, std::array<int32_t, 6> args, State& state,
                  DWORD timeout_override = 0, uint64_t request_id = 0) {
    if (!token_) return CallResult::Unavailable;
    Request request{kProtocolVersion, command, token_, args};
    request.request_id = request_id ? request_id : next_request_id_++;
    bool dispatched = false;
    const bool recover = command == Command::Key || command == Command::SetAscii;
    const bool replied = transport_.Call(request, state, recover, &dispatched, timeout_override);
    if (request.session != token_) return CallResult::Unavailable;
    if (replied && (state.session == token_ || command == Command::Close)) {
      if (!state.has_caret) last_placement_.reset();
      return CallResult::Success;
    }
    last_placement_.reset();
    // Keep the session for an in-flight request. The host may have applied it
    // even though the reply was lost, and the same request id must be retried.
    if (command != Command::Place && replied && !state.session) token_ = 0;
    if (!dispatched) return CallResult::NotSent;
    return replied && !state.session ? CallResult::SessionRejected : CallResult::Unavailable;
  }

  // A missing reply is ambiguous. Retry only on the original session and
  // never turn a subsequent rejection into permission to replay elsewhere.
  CallResult SendOnce(Command command, const std::array<int32_t, 6>& args, State& state) {
    const auto token = token_;
    const auto generation = generation_;
    const auto id = next_request_id_++;
    const auto result = Call(command, args, state, 0, id);
    if (result == CallResult::Success || result == CallResult::SessionRejected) return result;
    if (!token || token != token_ || generation != generation_) return CallResult::Unavailable;
    const auto retry = Call(command, args, state, 0, id);
    if (result == CallResult::Unavailable && retry != CallResult::Success)
      return CallResult::Unavailable;
    return retry;
  }

  CallResult SendCandidate(Command command, int value, uint32_t revision, State& state) {
    const std::array<int32_t, 6> args{value, static_cast<int32_t>(revision)};
    // Only selection has host-side deduplication. Page and preference
    // operations must not be applied twice.
    return command == Command::Select ? SendOnce(command, args, state) : Call(command, args, state);
  }

  bool SendInput(Command command, std::array<int32_t, 6> args, State& state,
                 std::optional<TfEditCookie> cookie = {}) {
    auto generation = generation_;
    if (!EnsureSession() || generation != generation_) return false;
    const auto result = SendOnce(command, args, state);
    if (generation != generation_) return false;
    if (result == CallResult::Success) return true;
    if (result == CallResult::SessionRejected) {
      const bool restore = cookie && command == Command::Key && composing_ && HasDocumentAnchor() &&
          (!spelling_.empty() || !snapshot_.empty());
      if (!EnsureSession()) {
        if (generation == generation_) ResetInput(cookie);
        return false;
      }
      if (generation != generation_) return false;
      // An idle session has no composition to tear down. Resetting it would
      // invalidate the first key after a host restart. If recovery failed,
      // allow only our own reset, never a reentrant edit or focus change.
      if ((composing_ || HasDocumentAnchor()) && (!restore || !RestoreSpelling())) {
        if (generation != generation_) return false;
        if (restore) ResetSession(Command::Clear);
        if (generation != generation_) return false;
        ResetInput(cookie);
        ++generation;
      }
      if (generation != generation_) return false;
      const auto retry = SendOnce(command, args, state);
      if (generation != generation_) return false;
      if (retry == CallResult::Success) return true;
    }
    token_ = 0;
    ResetInput(cookie);
    return false;
  }

  void ResetSession(Command command) {
    if (!token_) return;
    State reply;
    const auto result = Call(command, {}, reply);
    // Never let a missed reset (or a legacy Blur that only hid the popup)
    // carry a live spelling into the next document. Open replaces this session.
    if (command == Command::Close || result != CallResult::Success || !reply.handled || reply.composing)
      token_ = 0;
  }

  static LRESULT CALLBACK Notify(HWND window, UINT message, WPARAM word, LPARAM param) {
    if (message == WM_NCCREATE) {
      const auto* create = reinterpret_cast<const CREATESTRUCTW*>(param);
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    } else if (message == kFollowModeTip) {
      const auto service = reinterpret_cast<TextService*>(GetWindowLongPtrW(window, GWLP_USERDATA));
      if (service && service->mode_read_pending_) service->FollowModeTip();
      return 0;
    } else if (message == kTransportReady) {
      const auto service = reinterpret_cast<TextService*>(GetWindowLongPtrW(window, GWLP_USERDATA));
      if (service) service->TransportReady(word);
      return 0;
    } else if (message == kCandidateAction) {
      const auto service = reinterpret_cast<TextService*>(GetWindowLongPtrW(window, GWLP_USERDATA));
      const auto command = static_cast<Command>(LOWORD(param));
      if (service && (command == Command::Select || command == Command::Highlight || command == Command::Page ||
                      command == Command::CandidatePreference))
        service->CandidateAction(command, HIWORD(param), static_cast<uint32_t>(word));
      return 0;
    }
    return DefWindowProcW(window, message, word, param);
  }

  void CreateNotifyWindow() {
    std::lock_guard<std::mutex> lock(notify_class);
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = Notify;
    window_class.hInstance = module_instance;
    window_class.lpszClassName = kClientWindowClass;
    RegisterClassW(&window_class);
    notify_ = CreateWindowW(kClientWindowClass, nullptr, 0, 0, 0, 0, 0,
                            HWND_MESSAGE, nullptr, module_instance, this);
    if (!notify_) UnregisterClassW(kClientWindowClass, module_instance);
  }

  struct ShiftTap {
    ITfContext* context;
    int symbol;
    ULONGLONG started;
  };
  ComLifetime lifetime_;
  Client transport_;
  std::optional<ShiftTap> shift_tap_;
  std::bitset<256> shortcut_keys_;
  std::optional<std::array<int32_t, 6>> last_placement_;
  uint64_t token_ = 0;
  uint64_t next_request_id_ = 1;
  HANDLE warmup_event_ = nullptr;
  PTP_WAIT warmup_wait_ = nullptr;
  WPARAM warmup_id_ = 0;
  ReadyNotice warmup_notice_{};
  bool activation_ready_ = false;
  bool profile_pending_ = false;
  HWND notify_ = nullptr;
  ULONGLONG mode_follow_until_ = 0;
  bool mode_read_pending_ = false;
  std::optional<POINT> last_tip_;
  InlinePanel panel_;
  std::wstring startup_keys_;
  std::string spelling_;
  std::wstring snapshot_;
  uint64_t applied_revision_ = 0;
  std::wstring preedit_;
  HWND detached_target_ = nullptr;
  TfClientId client_ = TF_CLIENTID_NULL;
  TfGuidAtom attribute_ = TF_INVALID_GUIDATOM;
  DWORD flags_ = 0;
  DWORD manager_cookie_ = kNoCookie;
  DWORD focus_cookie_ = kNoCookie;
  DWORD profile_cookie_ = kNoCookie;
  DWORD edit_cookie_ = kNoCookie;
  DWORD layout_cookie_ = kNoCookie;
  DWORD conversion_cookie_ = kNoCookie;
  DWORD open_cookie_ = kNoCookie;
  DWORD element_id_ = kNoElement;
  unsigned generation_ = 0;
  bool advised_keys_ = false;
  bool composing_ = false;
  bool ascii_ = false;
  bool mode_initialized_ = false;
  bool changing_mode_ = false;
  bool show_popup_ = true;
  ComPtr<ITfThreadMgr> manager_;
  ComPtr<ITfKeystrokeMgr> keys_;
  ComPtr<ITfContext> context_;
  ComPtr<ITfComposition> composition_;
  ComPtr<ITfRange> popup_selection_;
  ComPtr<ITfUIElementMgr> ui_manager_;
  ComPtr<CandidateElement> element_;
  ComPtr<ITfLangBarItemMgr> bar_manager_;
  ComPtr<ModeButton> button_;
  ComPtr<ITfCompartment> conversion_;
  ComPtr<ITfCompartment> open_;
};

}  // namespace

HRESULT NewService(REFIID iid, void** out) {
  if (!out) return E_POINTER;
  *out = nullptr;
  auto* service = new (std::nothrow) TextService;
  if (!service) return E_OUTOFMEMORY;
  const auto result = service->QueryInterface(iid, out);
  service->Release();
  return result;
}

}  // namespace hanlin
