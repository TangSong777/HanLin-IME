#pragma once

#include <WeaselIPCData.h>
#include <vector>
#include <regex>
#include <iterator>
#include <d2d1.h>
#include <dwrite_2.h>
#include <memory>
#include <functional>
#include <WeaselUtility.h>

namespace weasel {

enum ClientCapabilities {
  INLINE_PREEDIT_CAPABLE = 1,
};

class UIImpl;
class DirectWriteResources;
template <class T>
using an = std::shared_ptr<T>;

using PDWR = an<DirectWriteResources>;
//
// 输入法界面接口类
//
class UI {
 public:
  UI() : pimpl_(0), in_server_(false) {}

  virtual ~UI() {
    if (pimpl_)
      Destroy(true);
    if (pDWR) {
      pDWR.reset();
    }
  }

  // 创建输入法界面
  bool Create(HWND parent);

  // 销毁界面
  void Destroy(bool full = false);

  // 界面显隐
  void Show();
  void Hide();
  void ShowWithTimeout(size_t millisec);
  bool IsCountingDown() const;
  bool IsShown() const;

  // 重绘界面
  void Refresh();

  // 置输入焦点位置（光标跟随时移动候选窗）但不重绘
  void UpdateInputPosition(RECT const& rc);
  void UpdateInputPosition(RECT const& rc, bool centered);

  // 更新界面显示内容
  void Update(Context const& ctx, Status const& status);

  Context& ctx() { return ctx_; }
  Context& octx() { return octx_; }
  Status& status() { return status_; }
  UIStyle& style() { return style_; }
  UIStyle& ostyle() { return ostyle_; }
  PDWR pdwr() { return pDWR; }
  bool GetIsReposition();
  bool& InServer() { return in_server_; }

  // Handle of the native candidate popup, or NULL when no popup currently
  // exists.  The decoded resources outlive the window, so callers that need to
  // display the surface again can distinguish "window still there" from
  // "window was disposed, resources retained" and re-create only the window.
  HWND panel_hwnd() const;
  using SurfaceSink = std::function<void(const void*, int, int,
      const std::vector<RECT>&, RECT, RECT)>;
  void RenderPanel(const Context& context, RECT caret, int hover, SurfaceSink sink);

  std::function<void(size_t, POINT)> candidate_menu;

  std::function<void(size_t* const, size_t* const, bool* const, bool* const)>&
  uiCallback() {
    return _UICallback;
  }
  void SetUICallBack(
      std::function<
          void(size_t* const, size_t* const, bool* const, bool* const)> const&
          func) {
    _UICallback = func;
  }

 private:
  UIImpl* pimpl_;
  PDWR pDWR;

  Context ctx_;
  Context octx_;
  Status status_;
  UIStyle style_;
  UIStyle ostyle_;
  bool in_server_;
  std::function<void(size_t* const, size_t* const, bool* const, bool* const)>
      _UICallback;
};

class DirectWriteResources {
 public:
  DirectWriteResources(weasel::UIStyle& style, UINT dpi, bool stock_formats = true);
  ~DirectWriteResources();

  HRESULT InitResources(const std::wstring& label_font_face,
                        const int& label_font_point,
                        const std::wstring& font_face,
                        const int& font_point,
                        const std::wstring& comment_font_face,
                        const int& comment_font_point,
                        const bool& vertical_text = false);
  HRESULT InitResources(const UIStyle& style, const UINT& dpi);

  static void SetEmojiFace(IDWriteTextLayout* layout, const wchar_t* text, UINT32 length);
  HRESULT CreateTextLayout(const std::wstring& text,
                           const int& nCount,
                           IDWriteTextFormat1* const txtFormat,
                           const float& width,
                           const float& height) {
    const auto result = pDWFactory->CreateTextLayout(
        text.c_str(), nCount, txtFormat, width, height,
        reinterpret_cast<IDWriteTextLayout**>(
            pTextLayout.ReleaseAndGetAddressOf()));
    if (SUCCEEDED(result)) SetEmojiFace(pTextLayout.Get(), text.c_str(), nCount);
    return result;
  }
  void DrawRect(D2D1_RECT_F* const rect,
                const float& strokeWidth = 1.0f,
                ID2D1StrokeStyle* const sstyle = (ID2D1StrokeStyle*)0) {
    pRenderTarget->DrawRectangle(rect, pBrush.Get(), strokeWidth, sstyle);
  }
  HRESULT GetLayoutOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangMetrics) {
    return pTextLayout->GetOverhangMetrics(overhangMetrics);
  }
  HRESULT GetLayoutMetrics(DWRITE_TEXT_METRICS* metrics) {
    return pTextLayout->GetMetrics(metrics);
  }
  HRESULT SetLayoutReadingDirection(const DWRITE_READING_DIRECTION& direct) {
    return pTextLayout->SetReadingDirection(direct);
  }
  HRESULT SetLayoutFlowDirection(const DWRITE_FLOW_DIRECTION& direct) {
    return pTextLayout->SetFlowDirection(direct);
  }
  void DrawTextLayoutAt(const D2D1_POINT_2F& point) {
    pRenderTarget->DrawTextLayout(point, pTextLayout.Get(), pBrush.Get(),
                                  D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  }
  HRESULT CreateBrush(const D2D1_COLOR_F& color) {
    return pRenderTarget->CreateSolidColorBrush(
        color, pBrush.ReleaseAndGetAddressOf());
  }
  void ResetLayout() { pTextLayout.Reset(); }
  void SetBrushColor(const D2D1_COLOR_F& color) { pBrush->SetColor(color); }
  void SetDpi(const UINT& dpi);
  // Both paint paths draw into a DIB device context that is kept between
  // frames. ID2D1DCRenderTarget::BindDC re-reads the bounds every call, so
  // remember the binding and skip the call while the surface and bounds are
  // unchanged; a recreated render target starts with an empty binding.
  HRESULT BindDC(HDC hdc, const RECT& rect);
  void InvalidateDCBinding() {
    bound_dc_ = NULL;
    bound_rect_ = {};
  }

  float dpiScaleFontPoint, dpiScaleLayout;
  ComPtr<ID2D1Factory> pD2d1Factory;
  ComPtr<IDWriteFactory2> pDWFactory;
  ComPtr<ID2D1DCRenderTarget> pRenderTarget;
  ComPtr<IDWriteTextFormat1> pPreeditTextFormat;
  ComPtr<IDWriteTextFormat1> pTextFormat;
  ComPtr<IDWriteTextFormat1> pLabelTextFormat;
  ComPtr<IDWriteTextFormat1> pCommentTextFormat;
  ComPtr<IDWriteTextLayout2> pTextLayout;
  ComPtr<ID2D1SolidColorBrush> pBrush;

 private:
  HDC bound_dc_ = NULL;
  RECT bound_rect_ = {};
  UIStyle& _style;
  void _ParseFontFace(const std::wstring& fontFaceStr,
                      DWRITE_FONT_WEIGHT& fontWeight,
                      DWRITE_FONT_STYLE& fontStyle);
  void _SetFontFallback(ComPtr<IDWriteTextFormat1>& pTextFormat,
                        const std::vector<std::wstring>& fontVector);
};
}  // namespace weasel
